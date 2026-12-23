// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_eligibility_utils.h"

#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/containers/span.h"
#import "base/functional/bind.h"
#import "base/location.h"
#import "base/memory/weak_ptr.h"
#import "base/strings/string_util.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/test_future.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_extractor_java_script_feature.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/test/providers/intelligence/proto_wrappers/test_page_context_wrapper_api.h"
#import "ios/public/provider/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_api.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

constexpr char kCheckShouldDetachFunction[] =
    "pageContextExtractor.checkShouldDetach";
constexpr char kShouldDetachPageContextKey[] = "shouldDetachPageContext";
constexpr char kEligibilityMetaTagsKey[] = "eligibilityMetaTags";
constexpr char kTestEligibilityTagName[] = "test-eligibility-tag";
constexpr base::TimeDelta kEligibilityCheckTimeout = base::Seconds(1);

bool CheckTestTagPresentAndValid(
    const GURL& url,
    std::optional<base::span<const ios::provider::PageContextMetaTag>> tags,
    std::string_view account_email) {
  if (!tags.has_value()) {
    return false;
  }
  for (const auto& tag : *tags) {
    if (tag.name == kTestEligibilityTagName &&
        base::EqualsCaseInsensitiveASCII(tag.content, "blocked")) {
      return false;
    }
  }
  return true;
}

void PostRemoveWebFrame(base::WeakPtr<web::WebState> web_state,
                        const std::string& frame_id) {
  // Defer removal past FakeWebFrameImpl::CallJavaScriptFunction() so the frame
  // outlives the synchronous call, while running before the posted JS reply.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<web::WebState> weak_web_state,
             const std::string& id) {
            if (!weak_web_state) {
              return;
            }
            if (auto* mgr = static_cast<web::FakeWebFramesManager*>(
                    weak_web_state->GetWebFramesManager(
                        PageContextExtractorJavaScriptFeature::GetInstance()
                            ->GetSupportedContentWorld()))) {
              mgr->RemoveWebFrame(id);
            }
          },
          std::move(web_state), frame_id));
}

class PageContextEligibilityUtilsTest : public PlatformTest {
 protected:
  explicit PageContextEligibilityUtilsTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT)
      : task_environment_(time_source) {}

  void SetUp() override {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    profile_ = std::move(builder).Build();
    web::test::OverrideJavaScriptFeatures(
        profile_.get(), {PageContextExtractorJavaScriptFeature::GetInstance()});
    web_state_.SetBrowserState(profile_.get());
  }

  void TearDown() override {
    ios::provider::test::ResetPageContextWrapperApiForTesting();
    PlatformTest::TearDown();
  }

  web::FakeWebFramesManager* AttachFramesManager() {
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    web::FakeWebFramesManager* ptr = frames_manager.get();
    web_state_.SetWebFramesManager(
        PageContextExtractorJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld(),
        std::move(frames_manager));
    return ptr;
  }

  void StubCheckShouldDetachResult(web::FakeWebFrame* frame,
                                   base::DictValue result) {
    stubbed_js_results_.push_back(
        std::make_unique<base::Value>(std::move(result)));
    frame->AddJsResultForFunctionCall(stubbed_js_results_.back().get(),
                                      kCheckShouldDetachFunction);
  }

  web::WebTaskEnvironment task_environment_;
  // Destroy `web_state_` before `stubbed_js_results_` and `profile_` because
  // attached `FakeWebFrame`s retain raw pointers to both.
  std::unique_ptr<TestProfileIOS> profile_;
  std::vector<std::unique_ptr<base::Value>> stubbed_js_results_;
  web::FakeWebState web_state_;
};

class PageContextEligibilityUtilsMockTimeTest
    : public PageContextEligibilityUtilsTest {
 protected:
  PageContextEligibilityUtilsMockTimeTest()
      : PageContextEligibilityUtilsTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

// Tests that `HasProtectedUrlInWebState` detects protected URLs across main
// frame URLs, subframe URLs, and inherited origins of `about:blank` frames.
TEST_F(PageContextEligibilityUtilsTest,
       HasProtectedUrlInWebStateDetectsMainSubframeAndInheritedOrigin) {
  ios::provider::test::SetProtectedUrlCallbackForTesting(base::BindRepeating(
      [](const GURL& url) { return url.host() == "restricted.example"; }));

  const GURL safe_url("https://example.com/page");
  web_state_.SetCurrentURL(safe_url);
  EXPECT_FALSE(HasProtectedUrlInWebState(&web_state_));

  web::FakeWebFramesManager* frames_manager = AttachFramesManager();
  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(safe_url);
  main_frame->set_url(safe_url);
  frames_manager->AddWebFrame(std::move(main_frame));
  EXPECT_FALSE(HasProtectedUrlInWebState(&web_state_));

  auto inherited_child = web::FakeWebFrame::CreateChildWebFrame(
      url::Origin::Create(GURL("https://restricted.example")));
  inherited_child->set_url(GURL("about:blank"));
  frames_manager->AddWebFrame(std::move(inherited_child));
  EXPECT_TRUE(HasProtectedUrlInWebState(&web_state_));
}

// Tests that removing a transient subframe only fails closed if its JS detach
// check had not returned a valid result before removal.
TEST_F(PageContextEligibilityUtilsTest,
       CheckWebStatePageContextEligibilityTransientEligibleSubframeRemoval) {
  ios::provider::test::SetPageContextEligibilityCallbackForTesting(
      base::BindRepeating(&CheckTestTagPresentAndValid));

  const GURL main_url("https://example.com/main");
  const GURL child_url("https://example.com/child");
  web_state_.SetCurrentURL(main_url);
  web::FakeWebFramesManager* frames_manager = AttachFramesManager();

  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(main_url);
  main_frame->set_browser_state(profile_.get());
  main_frame->set_url(main_url);
  StubCheckShouldDetachResult(
      main_frame.get(),
      base::DictValue().Set(kShouldDetachPageContextKey, false));
  frames_manager->AddWebFrame(std::move(main_frame));

  auto child_frame = web::FakeWebFrame::CreateChildWebFrame(child_url);
  child_frame->set_browser_state(profile_.get());
  child_frame->set_url(child_url);
  const std::string child_id = child_frame->GetFrameId();
  StubCheckShouldDetachResult(
      child_frame.get(), base::DictValue()
                             .Set(kShouldDetachPageContextKey, false)
                             .Set(kEligibilityMetaTagsKey,
                                  base::ListValue().Append(
                                      base::DictValue()
                                          .Set("name", kTestEligibilityTagName)
                                          .Set("content", "allowed"))));
  child_frame->SetJavaScriptFunctionCallback(
      kCheckShouldDetachFunction,
      base::BindRepeating(&PostRemoveWebFrame, web_state_.GetWeakPtr(),
                          child_id));
  frames_manager->AddWebFrame(std::move(child_frame));

  base::test::TestFuture<PageContextEligibilityCheckResult> eligible_future;
  CheckWebStatePageContextEligibility(&web_state_, kEligibilityCheckTimeout,
                                      eligible_future.GetCallback());
  EXPECT_TRUE(eligible_future.Get().is_eligible);

  // Removing an unstubbed subframe on a host that accepts `std::nullopt`
  // metadata (e.g., a transient ad iframe) does not block the page.
  ios::provider::test::SetPageContextEligibilityCallbackForTesting(
      base::BindRepeating(
          [](const GURL& url,
             std::optional<base::span<const ios::provider::PageContextMetaTag>>
                 tags,
             std::string_view account_email) {
            return url.path() != "/require-tags";
          }));

  auto allowed_unstubbed_child =
      web::FakeWebFrame::CreateChildWebFrame(child_url);
  allowed_unstubbed_child->set_browser_state(profile_.get());
  allowed_unstubbed_child->set_url(child_url);
  const std::string allowed_unstubbed_id =
      allowed_unstubbed_child->GetFrameId();
  allowed_unstubbed_child->SetJavaScriptFunctionCallback(
      kCheckShouldDetachFunction,
      base::BindRepeating(&PostRemoveWebFrame, web_state_.GetWeakPtr(),
                          allowed_unstubbed_id));
  frames_manager->AddWebFrame(std::move(allowed_unstubbed_child));

  base::test::TestFuture<PageContextEligibilityCheckResult>
      allowed_removed_future;
  CheckWebStatePageContextEligibility(&web_state_, kEligibilityCheckTimeout,
                                      allowed_removed_future.GetCallback());
  EXPECT_TRUE(allowed_removed_future.Get().is_eligible);

  // Removing an unstubbed subframe whose URL fails provider `std::nullopt`
  // eligibility still fails closed (`is_eligible == false`).
  const GURL required_tags_child_url("https://example.com/require-tags");
  auto required_tags_child =
      web::FakeWebFrame::CreateChildWebFrame(required_tags_child_url);
  required_tags_child->set_browser_state(profile_.get());
  required_tags_child->set_url(required_tags_child_url);
  const std::string required_tags_child_id = required_tags_child->GetFrameId();
  required_tags_child->SetJavaScriptFunctionCallback(
      kCheckShouldDetachFunction,
      base::BindRepeating(&PostRemoveWebFrame, web_state_.GetWeakPtr(),
                          required_tags_child_id));
  frames_manager->AddWebFrame(std::move(required_tags_child));

  base::test::TestFuture<PageContextEligibilityCheckResult> blocked_future;
  CheckWebStatePageContextEligibility(&web_state_, kEligibilityCheckTimeout,
                                      blocked_future.GetCallback());
  EXPECT_FALSE(blocked_future.Get().is_eligible);

  // Removing the main frame before it returns a JS result fails closed even
  // when the provider permits `std::nullopt` tags.
  frames_manager->RemoveWebFrame(
      frames_manager->GetMainWebFrame()->GetFrameId());
  auto unstubbed_main_frame = web::FakeWebFrame::CreateMainWebFrame(main_url);
  unstubbed_main_frame->set_browser_state(profile_.get());
  unstubbed_main_frame->set_url(main_url);
  const std::string unstubbed_main_id = unstubbed_main_frame->GetFrameId();
  unstubbed_main_frame->SetJavaScriptFunctionCallback(
      kCheckShouldDetachFunction,
      base::BindRepeating(&PostRemoveWebFrame, web_state_.GetWeakPtr(),
                          unstubbed_main_id));
  frames_manager->AddWebFrame(std::move(unstubbed_main_frame));

  base::test::TestFuture<PageContextEligibilityCheckResult> main_blocked_future;
  CheckWebStatePageContextEligibility(&web_state_, kEligibilityCheckTimeout,
                                      main_blocked_future.GetCallback());
  EXPECT_FALSE(main_blocked_future.Get().is_eligible);

  // Removing a stubbed main frame during the JS check also fails closed (e.g.
  // same-URL reload/unload right after JS replies) and invalidates snapshots.
  frames_manager->RemoveWebFrame(unstubbed_main_id);
  auto stubbed_main_frame = web::FakeWebFrame::CreateMainWebFrame(main_url);
  stubbed_main_frame->set_browser_state(profile_.get());
  stubbed_main_frame->set_url(main_url);
  const std::string stubbed_main_id = stubbed_main_frame->GetFrameId();
  StubCheckShouldDetachResult(
      stubbed_main_frame.get(),
      base::DictValue().Set(kShouldDetachPageContextKey, false));
  stubbed_main_frame->SetJavaScriptFunctionCallback(
      kCheckShouldDetachFunction,
      base::BindRepeating(&PostRemoveWebFrame, web_state_.GetWeakPtr(),
                          stubbed_main_id));
  frames_manager->AddWebFrame(std::move(stubbed_main_frame));

  base::test::TestFuture<PageContextEligibilityCheckResult>
      stubbed_main_removed_future;
  CheckWebStatePageContextEligibility(
      &web_state_, kEligibilityCheckTimeout,
      stubbed_main_removed_future.GetCallback());
  PageContextEligibilityCheckResult stubbed_main_removed_result =
      stubbed_main_removed_future.Take();
  EXPECT_FALSE(stubbed_main_removed_result.is_eligible);
  EXPECT_TRUE(stubbed_main_removed_result.snapshot.main_frame_id.has_value());
  EXPECT_FALSE(stubbed_main_removed_result.snapshot.inspected_main_frame_url
                   .has_value());
  // Even without `inspected_main_frame_url`, main-frame removal invalidates
  // the snapshot via `main_frame_id`.
  EXPECT_TRUE(HasWebStateEligibilitySnapshotChanged(
      &web_state_, stubbed_main_removed_result.snapshot));
}

// Tests that `HasWebStateEligibilitySnapshotChanged` and
// `HasUninspectedIneligibleUrlInWebState` detect URL, frame, and account
// changes after initial inspection.
TEST_F(
    PageContextEligibilityUtilsTest,
    CheckWebStatePageContextEligibilityDetectsSnapshotAndUninspectedChanges) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_.get()), "user@example.com",
      signin::ConsentLevel::kSignin);
  ios::provider::test::SetPageContextEligibilityCallbackForTesting(
      base::BindRepeating(
          [](const GURL& url,
             std::optional<base::span<const ios::provider::PageContextMetaTag>>
                 tags,
             std::string_view account_email) { return tags.has_value(); }));

  const GURL main_url("https://example.com/main");
  web_state_.SetCurrentURL(main_url);
  web::FakeWebFramesManager* frames_manager = AttachFramesManager();
  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(main_url);
  main_frame->set_browser_state(profile_.get());
  main_frame->set_url(main_url);
  StubCheckShouldDetachResult(
      main_frame.get(),
      base::DictValue().Set(kShouldDetachPageContextKey, false));
  frames_manager->AddWebFrame(std::move(main_frame));

  base::test::TestFuture<PageContextEligibilityCheckResult> future;
  CheckWebStatePageContextEligibility(&web_state_, kEligibilityCheckTimeout,
                                      future.GetCallback());
  PageContextEligibilityCheckResult result = future.Take();
  ASSERT_TRUE(result.is_eligible);
  EXPECT_EQ(result.snapshot.account_email, "user@example.com");
  EXPECT_FALSE(
      HasWebStateEligibilitySnapshotChanged(&web_state_, result.snapshot));
  EXPECT_FALSE(
      HasUninspectedIneligibleUrlInWebState(&web_state_, result.snapshot));

  signin::ClearPrimaryAccount(
      IdentityManagerFactory::GetForProfile(profile_.get()));
  EXPECT_TRUE(
      HasWebStateEligibilitySnapshotChanged(&web_state_, result.snapshot));
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_.get()), "user@example.com",
      signin::ConsentLevel::kSignin);
  EXPECT_FALSE(
      HasWebStateEligibilitySnapshotChanged(&web_state_, result.snapshot));

  const GURL child_url("https://example.com/new-child");
  auto child_frame = web::FakeWebFrame::CreateChildWebFrame(child_url);
  child_frame->set_browser_state(profile_.get());
  child_frame->set_url(child_url);
  frames_manager->AddWebFrame(std::move(child_frame));
  EXPECT_TRUE(
      HasWebStateEligibilitySnapshotChanged(&web_state_, result.snapshot));
  EXPECT_TRUE(
      HasUninspectedIneligibleUrlInWebState(&web_state_, result.snapshot));
}

// Tests that `HasWebStateEligibilitySnapshotChanged` ignores benign subframe
// removals after inspection, while still detecting a null WebState or main
// frame removal.
TEST_F(
    PageContextEligibilityUtilsTest,
    HasWebStateEligibilitySnapshotChangedIgnoresRemovedSubframeChecksMainFrame) {
  const GURL main_url("https://example.com/main");
  const GURL child_url("https://example.com/child");
  web_state_.SetCurrentURL(main_url);
  web::FakeWebFramesManager* frames_manager = AttachFramesManager();

  std::unique_ptr<web::FakeWebFrame> main_frame =
      web::FakeWebFrame::CreateMainWebFrame(main_url);
  main_frame->set_browser_state(profile_.get());
  main_frame->set_url(main_url);
  const std::string main_id = main_frame->GetFrameId();
  StubCheckShouldDetachResult(
      main_frame.get(),
      base::DictValue().Set(kShouldDetachPageContextKey, false));
  frames_manager->AddWebFrame(std::move(main_frame));

  std::unique_ptr<web::FakeWebFrame> child_frame =
      web::FakeWebFrame::CreateChildWebFrame(child_url);
  child_frame->set_browser_state(profile_.get());
  child_frame->set_url(child_url);
  const std::string child_id = child_frame->GetFrameId();
  StubCheckShouldDetachResult(
      child_frame.get(),
      base::DictValue().Set(kShouldDetachPageContextKey, false));
  frames_manager->AddWebFrame(std::move(child_frame));

  base::test::TestFuture<PageContextEligibilityCheckResult> future;
  CheckWebStatePageContextEligibility(&web_state_, kEligibilityCheckTimeout,
                                      future.GetCallback());
  PageContextEligibilityCheckResult result = future.Take();
  ASSERT_TRUE(result.is_eligible);
  EXPECT_FALSE(
      HasWebStateEligibilitySnapshotChanged(&web_state_, result.snapshot));

  // Removing a subframe does not invalidate the snapshot.
  frames_manager->RemoveWebFrame(child_id);
  EXPECT_FALSE(
      HasWebStateEligibilitySnapshotChanged(&web_state_, result.snapshot));

  // Null WebState or removing the main frame (including when inspected URL
  // was not recorded, via `main_frame_id`) invalidates it.
  EXPECT_TRUE(HasWebStateEligibilitySnapshotChanged(nullptr, result.snapshot));
  PageContextEligibilitySnapshot snapshot_without_inspected_url =
      result.snapshot;
  snapshot_without_inspected_url.inspected_main_frame_url.reset();
  frames_manager->RemoveWebFrame(main_id);
  EXPECT_TRUE(
      HasWebStateEligibilitySnapshotChanged(&web_state_, result.snapshot));
  EXPECT_TRUE(HasWebStateEligibilitySnapshotChanged(
      &web_state_, snapshot_without_inspected_url));
}

// Tests that a pending same-origin visible URL targeting a protected path
// fails closed even when the main frame already passed JS inspection.
TEST_F(
    PageContextEligibilityUtilsTest,
    CheckWebStatePageContextEligibilityBlocksOnSameOriginProtectedVisibleUrl) {
  ios::provider::test::SetProtectedUrlCallbackForTesting(base::BindRepeating(
      [](const GURL& url) { return url.path() == "/restricted"; }));
  ios::provider::test::SetPageContextEligibilityCallbackForTesting(
      base::BindRepeating(
          [](const GURL& url,
             std::optional<base::span<const ios::provider::PageContextMetaTag>>
                 tags,
             std::string_view account_email) { return true; }));

  const GURL safe_url("https://example.com/safe");
  const GURL protected_visible_url("https://example.com/restricted");
  web_state_.SetCurrentURL(safe_url);
  web::FakeWebFramesManager* frames_manager = AttachFramesManager();
  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(safe_url);
  main_frame->set_browser_state(profile_.get());
  main_frame->set_url(safe_url);
  StubCheckShouldDetachResult(
      main_frame.get(),
      base::DictValue().Set(kShouldDetachPageContextKey, false));
  main_frame->SetJavaScriptFunctionCallback(
      kCheckShouldDetachFunction,
      base::BindRepeating(
          [](base::WeakPtr<web::WebState> weak_web_state, const GURL& url) {
            base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE,
                base::BindOnce(
                    [](base::WeakPtr<web::WebState> state, const GURL& target) {
                      if (state) {
                        static_cast<web::FakeWebState*>(state.get())
                            ->SetVisibleURL(target);
                      }
                    },
                    std::move(weak_web_state), url));
          },
          web_state_.GetWeakPtr(), protected_visible_url));
  frames_manager->AddWebFrame(std::move(main_frame));

  base::test::TestFuture<PageContextEligibilityCheckResult> future;
  CheckWebStatePageContextEligibility(&web_state_, kEligibilityCheckTimeout,
                                      future.GetCallback());
  EXPECT_FALSE(future.Get().is_eligible);
}

// Tests that `shouldDetachPageContext: true` returned by a frame blocks
// eligibility.
TEST_F(PageContextEligibilityUtilsTest,
       CheckWebStatePageContextEligibilityBlocksOnShouldDetach) {
  const GURL main_url("https://example.com/main");
  web_state_.SetCurrentURL(main_url);
  web::FakeWebFramesManager* frames_manager = AttachFramesManager();
  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(main_url);
  main_frame->set_browser_state(profile_.get());
  main_frame->set_url(main_url);
  StubCheckShouldDetachResult(
      main_frame.get(),
      base::DictValue().Set(kShouldDetachPageContextKey, true));
  frames_manager->AddWebFrame(std::move(main_frame));

  base::test::TestFuture<PageContextEligibilityCheckResult> future;
  CheckWebStatePageContextEligibility(&web_state_, kEligibilityCheckTimeout,
                                      future.GetCallback());
  EXPECT_FALSE(future.Get().is_eligible);
}

// Tests that changing the primary account while `CheckShouldDetach()` is in
// flight fails closed.
TEST_F(PageContextEligibilityUtilsTest,
       CheckWebStatePageContextEligibilityBlocksOnAccountChangeDuringCheck) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_.get()), "user@example.com",
      signin::ConsentLevel::kSignin);

  const GURL main_url("https://example.com/main");
  web_state_.SetCurrentURL(main_url);
  web::FakeWebFramesManager* frames_manager = AttachFramesManager();
  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(main_url);
  main_frame->set_browser_state(profile_.get());
  main_frame->set_url(main_url);
  StubCheckShouldDetachResult(
      main_frame.get(),
      base::DictValue().Set(kShouldDetachPageContextKey, false));
  main_frame->SetJavaScriptFunctionCallback(
      kCheckShouldDetachFunction,
      base::BindRepeating(
          [](base::WeakPtr<web::WebState> weak_web_state) {
            base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE,
                base::BindOnce(
                    [](base::WeakPtr<web::WebState> state) {
                      if (!state) {
                        return;
                      }
                      if (ProfileIOS* profile = ProfileIOS::FromBrowserState(
                              state->GetBrowserState())) {
                        signin::ClearPrimaryAccount(
                            IdentityManagerFactory::GetForProfile(profile));
                      }
                    },
                    std::move(weak_web_state)));
          },
          web_state_.GetWeakPtr()));
  frames_manager->AddWebFrame(std::move(main_frame));

  base::test::TestFuture<PageContextEligibilityCheckResult> future;
  CheckWebStatePageContextEligibility(&web_state_, kEligibilityCheckTimeout,
                                      future.GetCallback());
  EXPECT_FALSE(future.Get().is_eligible);
}

// Tests that `CheckWebStatePageContextEligibility` fails closed on outer
// timeout when a frame does not respond.
TEST_F(PageContextEligibilityUtilsMockTimeTest,
       CheckWebStatePageContextEligibilityFailsClosedOnTimeout) {
  const GURL main_url("https://example.com/slow");
  web_state_.SetCurrentURL(main_url);
  web::FakeWebFramesManager* frames_manager = AttachFramesManager();
  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(main_url);
  main_frame->set_browser_state(profile_.get());
  main_frame->set_url(main_url);
  main_frame->set_force_timeout(true);
  frames_manager->AddWebFrame(std::move(main_frame));

  base::test::TestFuture<PageContextEligibilityCheckResult> future;
  CheckWebStatePageContextEligibility(&web_state_, kEligibilityCheckTimeout,
                                      future.GetCallback());
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(future.IsReady());

  task_environment_.FastForwardBy(kEligibilityCheckTimeout);
  EXPECT_FALSE(future.Get().is_eligible);
}

}  // namespace

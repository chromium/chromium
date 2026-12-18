// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_surface_registry.h"

#include <memory>
#include <string>
#include <vector>

#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/scoped_feature_list.h"
#include "base/types/pass_key.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_tab_data.h"
#include "chrome/browser/actor/headless_web_contents_manager.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/password_manager/content/browser/content_password_manager_driver_factory.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

using ::testing::ElementsAre;
using ::testing::Return;

base::PassKey<ActorKeyedService> TestPassKey() {
  return ActorKeyedService::GetPassKeyForTesting();
}

// Records destroyed surfaces and checks each handle is already null.
class DestroyedSurfaceRecorder : public ActorSurfaceRegistry::Observer {
 public:
  // ActorSurfaceRegistry::Observer:
  void OnActorSurfaceDestroyed(
      ActorSurfaceHandle actor_surface_handle) override {
    EXPECT_EQ(actor_surface_handle.Get(), nullptr);
    destroyed.push_back(actor_surface_handle);
  }

  std::vector<ActorSurfaceHandle> destroyed;
};

void ObserveContentWithTitle(ActorTabData& tab_data, const std::string& title) {
  optimization_guide::proto::AnnotatedPageContent content;
  content.mutable_main_frame_data()->set_title(title);
  tab_data.DidObserveContent(content, ApcSource::kActor);
}

class ActorSurfaceRegistryTest : public testing::Test {
 public:
  void SetUp() override {
    web_contents1_ =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    headless_manager_ = std::make_unique<HeadlessWebContentsManager>(&profile_);
    registry_ = std::make_unique<ActorSurfaceRegistry>(headless_manager_.get());
    ON_CALL(mock_tab1_, GetContents())
        .WillByDefault(Return(web_contents1_.get()));
    ON_CALL(mock_tab2_, GetContents())
        .WillByDefault(Return(web_contents1_.get()));
  }

  void TearDown() override {
    registry_.reset();
    headless_manager_.reset();
    web_contents1_.reset();
  }

 protected:
  tabs::TabHandle tab_handle() { return mock_tab1_.GetHandle(); }

  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  std::unique_ptr<content::WebContents> web_contents1_;
  std::unique_ptr<HeadlessWebContentsManager> headless_manager_;
  std::unique_ptr<ActorSurfaceRegistry> registry_;
  tabs::MockTabInterface mock_tab1_;
  tabs::MockTabInterface mock_tab2_;
};

TEST_F(ActorSurfaceRegistryTest, CreateForHeadlessIsIdempotent) {
  content::WebContents* contents = headless_manager_->Create();

  ActorSurface* surface = registry_->CreateForHeadless(contents, TestPassKey());
  ASSERT_TRUE(surface);
  EXPECT_FALSE(surface->IsTab());
  EXPECT_EQ(surface->GetWebContents(), contents);
  EXPECT_EQ(surface->GetHandle().Get(), surface);
  EXPECT_EQ(registry_->CreateForHeadless(contents, TestPassKey()), surface);
  EXPECT_EQ(registry_->size(), 1u);

  EXPECT_EQ(registry_->GetForHeadless(contents), surface);
  EXPECT_EQ(registry_->GetForTab(tab_handle()), nullptr);
}

TEST_F(ActorSurfaceRegistryTest,
       CreateHeadlessWebContentsUsesManagerOwnedContents) {
  ActorSurface* surface = registry_->CreateHeadlessWebContents(TestPassKey());
  ASSERT_TRUE(surface);
  EXPECT_FALSE(surface->IsTab());
  EXPECT_EQ(surface->GetWebContents()->GetDelegate(), headless_manager_.get());
  EXPECT_EQ(registry_->GetForHeadless(surface->GetWebContents()), surface);
  EXPECT_EQ(registry_->size(), 1u);
}

// Actor tools such as ChangePasswordTool, AttemptLoginTool and
// AttemptFormFillingTool need the autofill and password manager clients. A tab
// gets them from TabFeatures; a headless page gets them from the registry.
TEST_F(ActorSurfaceRegistryTest, CreateHeadlessWebContentsAttachesToolHelpers) {
  ActorSurface* surface = registry_->CreateHeadlessWebContents(TestPassKey());
  ASSERT_TRUE(surface);
  content::WebContents* contents = surface->GetWebContents();

  EXPECT_TRUE(autofill::ContentAutofillClient::FromWebContents(contents));
  EXPECT_TRUE(ChromePasswordManagerClient::FromWebContents(contents));
  EXPECT_TRUE(
      password_manager::ContentPasswordManagerDriverFactory::FromWebContents(
          contents));
}

TEST_F(ActorSurfaceRegistryTest, DestroyHeadlessSurfaceDestroysContents) {
  ActorSurface* surface = registry_->CreateHeadlessWebContents(TestPassKey());
  const ActorSurfaceHandle actor_surface_handle = surface->GetHandle();
  content::WebContentsDestroyedWatcher watcher(surface->GetWebContents());

  registry_->DestroyHeadlessActorSurface(actor_surface_handle, TestPassKey());

  EXPECT_EQ(actor_surface_handle.Get(), nullptr);
  EXPECT_EQ(registry_->Get(actor_surface_handle), nullptr);
  EXPECT_EQ(registry_->size(), 0u);
  EXPECT_TRUE(watcher.IsDestroyed());

  // Destroying it again is a no-op.
  registry_->DestroyHeadlessActorSurface(actor_surface_handle, TestPassKey());
}

// A headless page can't close itself: its surface and WebContents stay until
// DestroyHeadlessActorSurface().
TEST_F(ActorSurfaceRegistryTest, HeadlessPageClosingItselfKeepsSurface) {
  ActorSurface* surface = registry_->CreateHeadlessWebContents(TestPassKey());
  const ActorSurfaceHandle actor_surface_handle = surface->GetHandle();
  content::WebContents* contents = surface->GetWebContents();
  content::WebContentsDestroyedWatcher watcher(contents);

  // The page closing itself, e.g. through window.close().
  contents->Close();

  EXPECT_FALSE(watcher.IsDestroyed());
  EXPECT_EQ(registry_->Get(actor_surface_handle), surface);
  EXPECT_EQ(surface->GetWebContents(), contents);

  registry_->DestroyHeadlessActorSurface(actor_surface_handle, TestPassKey());
  EXPECT_TRUE(watcher.IsDestroyed());
}

TEST_F(ActorSurfaceRegistryTest, PromotionKeepsHandleAndRetargetsLookups) {
  ActorSurface* surface = registry_->CreateHeadlessWebContents(TestPassKey());
  content::WebContents* contents = surface->GetWebContents();
  const ActorSurfaceHandle actor_surface_handle = surface->GetHandle();

  // Promotion parents the same WebContents into a tab.
  ON_CALL(mock_tab1_, GetContents()).WillByDefault(Return(contents));
  tabs::TabLookupFromWebContents::CreateForWebContents(contents, &mock_tab1_);
  registry_->OnSurfacePromoted(actor_surface_handle);

  EXPECT_EQ(surface->GetHandle(), actor_surface_handle);
  EXPECT_EQ(actor_surface_handle.Get(), surface);
  EXPECT_TRUE(surface->IsTab());
  EXPECT_EQ(surface->GetTabHandle(), tab_handle());
  EXPECT_EQ(surface->GetWebContents(), contents);

  EXPECT_EQ(registry_->GetForTab(tab_handle()), surface);
  EXPECT_EQ(registry_->GetForTab(tab_handle())->GetHandle(),
            actor_surface_handle);
  EXPECT_EQ(registry_->GetForHeadless(contents), nullptr);
}

// The last observation is kept across promotion: it is the same WebContents,
// so it still describes the page the model last saw.
TEST_F(ActorSurfaceRegistryTest, PromotionKeepsActorTabData) {
  ActorSurface* surface = registry_->CreateHeadlessWebContents(TestPassKey());
  content::WebContents* contents = surface->GetWebContents();
  ActorTabData* tab_data = surface->GetActorTabData();
  ObserveContentWithTitle(*tab_data, "headless");

  ON_CALL(mock_tab1_, GetContents()).WillByDefault(Return(contents));
  tabs::TabLookupFromWebContents::CreateForWebContents(contents, &mock_tab1_);
  registry_->OnSurfacePromoted(surface->GetHandle());

  ASSERT_TRUE(surface->IsTab());
  EXPECT_EQ(surface->GetActorTabData(), tab_data);
  const optimization_guide::proto::AnnotatedPageContent* observed =
      surface->GetActorTabData()->GetLastObservedPageContent();
  ASSERT_TRUE(observed);
  EXPECT_EQ(observed->main_frame_data().title(), "headless");
}

TEST_F(ActorSurfaceRegistryTest, DemotionKeepsHandleAndRetargetsLookups) {
  registry_->OnTabCreated(mock_tab1_);
  ActorSurface* surface = registry_->GetForTab(tab_handle());
  ASSERT_TRUE(surface);
  const ActorSurfaceHandle actor_surface_handle = surface->GetHandle();

  registry_->OnSurfaceWillBeDemoted(actor_surface_handle);

  EXPECT_EQ(surface->GetHandle(), actor_surface_handle);
  EXPECT_EQ(actor_surface_handle.Get(), surface);
  EXPECT_FALSE(surface->IsTab());
  EXPECT_EQ(surface->GetWebContents(), web_contents1_.get());

  EXPECT_EQ(registry_->GetForHeadless(web_contents1_.get()), surface);
  EXPECT_EQ(registry_->GetForTab(tab_handle()), nullptr);
}

TEST_F(ActorSurfaceRegistryTest, DemotionKeepsActorTabData) {
  registry_->OnTabCreated(mock_tab1_);
  ActorSurface* surface = registry_->GetForTab(tab_handle());
  ASSERT_TRUE(surface);
  ActorTabData* tab_data = surface->GetActorTabData();
  ObserveContentWithTitle(*tab_data, "tab");

  registry_->OnSurfaceWillBeDemoted(surface->GetHandle());

  ASSERT_FALSE(surface->IsTab());
  EXPECT_EQ(surface->GetActorTabData(), tab_data);
  const optimization_guide::proto::AnnotatedPageContent* observed =
      surface->GetActorTabData()->GetLastObservedPageContent();
  ASSERT_TRUE(observed);
  EXPECT_EQ(observed->main_frame_data().title(), "tab");
}

TEST_F(ActorSurfaceRegistryTest, TabSurfaceHandleIsTabHandleValue) {
  base::test::ScopedFeatureList feature_list(kUseTabHandleAsSurfaceHandle);
  const tabs::TabHandle tab1 = mock_tab1_.GetHandle();
  const tabs::TabHandle tab2 = mock_tab2_.GetHandle();

  registry_->OnTabCreated(mock_tab1_);
  registry_->OnTabCreated(mock_tab2_);
  const ActorSurfaceHandle handle1 = registry_->GetForTab(tab1)->GetHandle();
  const ActorSurfaceHandle handle2 = registry_->GetForTab(tab2)->GetHandle();

  EXPECT_EQ(handle1.raw_value(), tab1.raw_value());
  EXPECT_EQ(handle2.raw_value(), tab2.raw_value());
  EXPECT_NE(handle1, handle2);
}

TEST_F(ActorSurfaceRegistryTest, HeadlessHandlesAreNegativeAndDistinct) {
  base::test::ScopedFeatureList feature_list(kUseTabHandleAsSurfaceHandle);
  const ActorSurfaceHandle first =
      registry_->CreateHeadlessWebContents(TestPassKey())->GetHandle();
  const ActorSurfaceHandle second =
      registry_->CreateHeadlessWebContents(TestPassKey())->GetHandle();

  EXPECT_LT(first.raw_value(), 0);
  EXPECT_EQ(second.raw_value(), first.raw_value() - 1);
}

TEST_F(ActorSurfaceRegistryTest, IndependentHandlesShareOneCounter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kUseTabHandleAsSurfaceHandle);

  registry_->OnTabCreated(mock_tab1_);
  const ActorSurfaceHandle first =
      registry_->GetForTab(tab_handle())->GetHandle();
  const ActorSurfaceHandle second =
      registry_->CreateHeadlessWebContents(TestPassKey())->GetHandle();

  EXPECT_GT(first.raw_value(), 0);
  EXPECT_EQ(second.raw_value(), first.raw_value() + 1);
}

TEST_F(ActorSurfaceRegistryTest,
       CrossProfileHandleGetIsGlobalAndRegistryGetIsProfileScoped) {
  TestingProfile other_profile;
  HeadlessWebContentsManager other_headless_manager(&other_profile);
  ActorSurfaceRegistry other_registry(&other_headless_manager);

  ActorSurface* surface1 = registry_->CreateHeadlessWebContents(TestPassKey());
  ActorSurface* surface2 =
      other_registry.CreateHeadlessWebContents(TestPassKey());
  ASSERT_TRUE(surface1);
  ASSERT_TRUE(surface2);

  const ActorSurfaceHandle handle1 = surface1->GetHandle();
  const ActorSurfaceHandle handle2 = surface2->GetHandle();
  EXPECT_NE(handle1, handle2);

  // ActorSurfaceHandle::Get() is process-wide.
  EXPECT_EQ(handle1.Get(), surface1);
  EXPECT_EQ(handle2.Get(), surface2);

  // ActorSurfaceRegistry::Get() is scoped to its own profile's surfaces.
  EXPECT_EQ(registry_->Get(handle1), surface1);
  EXPECT_EQ(registry_->Get(handle2), nullptr);
  EXPECT_EQ(other_registry.Get(handle2), surface2);
  EXPECT_EQ(other_registry.Get(handle1), nullptr);
}

TEST_F(ActorSurfaceRegistryTest, OnTabCreatedIsIdempotent) {
  registry_->OnTabCreated(mock_tab1_);
  ActorSurface* surface = registry_->GetForTab(tab_handle());
  ASSERT_TRUE(surface);
  EXPECT_TRUE(surface->IsTab());
  EXPECT_EQ(surface->GetHandle().Get(), surface);
  EXPECT_EQ(registry_->Get(surface->GetHandle()), surface);
  EXPECT_EQ(registry_->size(), 1u);

  registry_->OnTabCreated(mock_tab1_);
  EXPECT_EQ(registry_->GetForTab(tab_handle()), surface);
  EXPECT_EQ(registry_->size(), 1u);
}

TEST_F(ActorSurfaceRegistryTest, OnTabCreatedForCrossProfileTabDoesNothing) {
  TestingProfile other_profile;
  std::unique_ptr<content::WebContents> other_contents =
      content::WebContentsTester::CreateTestWebContents(&other_profile,
                                                        nullptr);
  tabs::MockTabInterface other_tab;
  ON_CALL(other_tab, GetContents()).WillByDefault(Return(other_contents.get()));

  registry_->OnTabCreated(other_tab);
  EXPECT_EQ(registry_->GetForTab(other_tab.GetHandle()), nullptr);
  EXPECT_EQ(registry_->size(), 0u);
}

TEST_F(ActorSurfaceRegistryTest, OnTabCreatedPromotesExistingHeadlessSurface) {
  ActorSurface* surface = registry_->CreateHeadlessWebContents(TestPassKey());
  content::WebContents* contents = surface->GetWebContents();
  const ActorSurfaceHandle actor_surface_handle = surface->GetHandle();

  ON_CALL(mock_tab1_, GetContents()).WillByDefault(Return(contents));
  tabs::TabLookupFromWebContents::CreateForWebContents(contents, &mock_tab1_);

  registry_->OnTabCreated(mock_tab1_);

  EXPECT_EQ(surface->GetHandle(), actor_surface_handle);
  EXPECT_EQ(actor_surface_handle.Get(), surface);
  EXPECT_TRUE(surface->IsTab());
  EXPECT_EQ(surface->GetTabHandle(), tab_handle());
  EXPECT_EQ(registry_->GetForTab(tab_handle()), surface);
  EXPECT_EQ(registry_->GetForHeadless(contents), nullptr);
  EXPECT_EQ(registry_->size(), 1u);

  // Subsequent OnSurfacePromoted() call is a safe no-op.
  registry_->OnSurfacePromoted(actor_surface_handle);
  EXPECT_EQ(registry_->GetForTab(tab_handle()), surface);
  EXPECT_EQ(registry_->size(), 1u);
}

TEST_F(ActorSurfaceRegistryTest, OnTabWillBeDestroyedDestroysSurface) {
  registry_->OnTabCreated(mock_tab1_);
  ActorSurface* surface = registry_->GetForTab(tab_handle());
  ASSERT_TRUE(surface);
  const ActorSurfaceHandle actor_surface_handle = surface->GetHandle();

  registry_->OnTabWillBeDestroyed(tab_handle());

  EXPECT_EQ(actor_surface_handle.Get(), nullptr);
  EXPECT_EQ(registry_->Get(actor_surface_handle), nullptr);
  EXPECT_EQ(registry_->GetForTab(tab_handle()), nullptr);
  EXPECT_EQ(registry_->size(), 0u);

  // Subsequent OnTabWillBeDestroyed is a no-op.
  registry_->OnTabWillBeDestroyed(tab_handle());
  EXPECT_EQ(registry_->size(), 0u);
}

TEST_F(ActorSurfaceRegistryTest,
       OnTabWillBeDestroyedAfterDemotionKeepsHeadlessSurface) {
  registry_->OnTabCreated(mock_tab1_);
  ActorSurface* surface = registry_->GetForTab(tab_handle());
  ASSERT_TRUE(surface);
  const ActorSurfaceHandle actor_surface_handle = surface->GetHandle();
  DestroyedSurfaceRecorder recorder;
  base::ScopedObservation<ActorSurfaceRegistry, ActorSurfaceRegistry::Observer>
      observation(&recorder);
  observation.Observe(registry_.get());

  registry_->OnSurfaceWillBeDemoted(actor_surface_handle);
  registry_->OnTabWillBeDestroyed(tab_handle());

  EXPECT_EQ(actor_surface_handle.Get(), surface);
  EXPECT_FALSE(surface->IsTab());
  EXPECT_EQ(registry_->GetForHeadless(web_contents1_.get()), surface);
  EXPECT_EQ(registry_->size(), 1u);
  EXPECT_TRUE(recorder.destroyed.empty());
}

TEST_F(ActorSurfaceRegistryTest, NotifiesObserversWhenTabSurfaceIsDestroyed) {
  registry_->OnTabCreated(mock_tab1_);
  ActorSurface* surface = registry_->GetForTab(tab_handle());
  ASSERT_TRUE(surface);
  const ActorSurfaceHandle actor_surface_handle = surface->GetHandle();
  DestroyedSurfaceRecorder recorder;
  base::ScopedObservation<ActorSurfaceRegistry, ActorSurfaceRegistry::Observer>
      observation(&recorder);
  observation.Observe(registry_.get());

  registry_->OnTabWillBeDestroyed(tab_handle());
  // The tab no longer has a surface, so this is a no-op.
  registry_->OnTabWillBeDestroyed(tab_handle());

  EXPECT_THAT(recorder.destroyed, ElementsAre(actor_surface_handle));
}

TEST_F(ActorSurfaceRegistryTest,
       NotifiesObserversWhenHeadlessSurfaceIsDestroyed) {
  const ActorSurfaceHandle actor_surface_handle =
      registry_->CreateHeadlessWebContents(TestPassKey())->GetHandle();
  DestroyedSurfaceRecorder recorder;
  base::ScopedObservation<ActorSurfaceRegistry, ActorSurfaceRegistry::Observer>
      observation(&recorder);
  observation.Observe(registry_.get());

  registry_->DestroyHeadlessActorSurface(actor_surface_handle, TestPassKey());
  // Destroying it again is a no-op.
  registry_->DestroyHeadlessActorSurface(actor_surface_handle, TestPassKey());

  EXPECT_THAT(recorder.destroyed, ElementsAre(actor_surface_handle));
}

TEST_F(ActorSurfaceRegistryTest, FromTabReturnsTabSurfaceHandle) {
  EXPECT_TRUE(ActorSurfaceHandle::From(tab_handle()).is_null());

  registry_->OnTabCreated(mock_tab1_);
  ActorSurface* surface = registry_->GetForTab(tab_handle());
  ASSERT_TRUE(surface);

  const ActorSurfaceHandle actor_surface_handle =
      ActorSurfaceHandle::From(tab_handle());
  EXPECT_EQ(actor_surface_handle, surface->GetHandle());
  EXPECT_EQ(actor_surface_handle.Get(), surface);
  EXPECT_EQ(actor_surface_handle.GetTabHandle(), tab_handle());
}

// TODO(crbug.com/585643254): Fails in batched runs on Android because the
// global handle counters can make the tab and surface raw values coincide.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_FromTabWithIndependentHandles \
  DISABLED_FromTabWithIndependentHandles
#else
#define MAYBE_FromTabWithIndependentHandles FromTabWithIndependentHandles
#endif
TEST_F(ActorSurfaceRegistryTest, MAYBE_FromTabWithIndependentHandles) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kUseTabHandleAsSurfaceHandle);

  // Mint a handle first so tab and surface raw values diverge.
  registry_->CreateHeadlessWebContents(TestPassKey());
  registry_->OnTabCreated(mock_tab1_);
  ActorSurface* surface = registry_->GetForTab(tab_handle());
  ASSERT_TRUE(surface);
  ASSERT_NE(surface->GetHandle().raw_value(), tab_handle().raw_value());

  EXPECT_EQ(ActorSurfaceHandle::From(tab_handle()), surface->GetHandle());
  EXPECT_EQ(surface->GetHandle().GetTabHandle(), tab_handle());
}

TEST_F(ActorSurfaceRegistryTest, FromTabReturnsNullWithoutSurface) {
  EXPECT_TRUE(ActorSurfaceHandle::From(tabs::TabHandle::Null()).is_null());
  EXPECT_EQ(ActorSurfaceHandle::Null().GetTabHandle(), tabs::TabHandle::Null());

  registry_->OnTabCreated(mock_tab1_);
  const ActorSurfaceHandle actor_surface_handle =
      ActorSurfaceHandle::From(tab_handle());
  ASSERT_FALSE(actor_surface_handle.is_null());

  // A tab without a surface (here: never registered) maps to null.
  EXPECT_TRUE(ActorSurfaceHandle::From(mock_tab2_.GetHandle()).is_null());

  // Once the surface is gone and the current task has completed, both
  // directions map to null.
  registry_->OnTabWillBeDestroyed(tab_handle());
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(ActorSurfaceHandle::From(tab_handle()).is_null());
  EXPECT_EQ(actor_surface_handle.GetTabHandle(), tabs::TabHandle::Null());
}

TEST_F(ActorSurfaceRegistryTest, FromTabResolvesSurfaceDestroyedInSameTask) {
  registry_->OnTabCreated(mock_tab1_);
  const ActorSurfaceHandle actor_surface_handle =
      ActorSurfaceHandle::From(tab_handle());
  ASSERT_FALSE(actor_surface_handle.is_null());

  // Mirrors tab closure: the surface is destroyed with the tab's TabFeatures
  // before TabStripModel observers are notified, within the same task. Those
  // observers must still be able to map between the tab and its surface
  // handle in both directions.
  registry_->OnTabWillBeDestroyed(tab_handle());
  EXPECT_EQ(ActorSurfaceHandle::From(tab_handle()), actor_surface_handle);
  EXPECT_FALSE(actor_surface_handle.Get());
  EXPECT_EQ(actor_surface_handle.GetTabHandle(), tab_handle());

  // The mapping is dropped once the current task completes.
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(ActorSurfaceHandle::From(tab_handle()).is_null());
  EXPECT_EQ(actor_surface_handle.GetTabHandle(), tabs::TabHandle::Null());
}

TEST_F(ActorSurfaceRegistryTest, FromWebContentsReturnsTabSurfaceHandle) {
  registry_->OnTabCreated(mock_tab1_);
  const ActorSurfaceHandle actor_surface_handle =
      ActorSurfaceHandle::From(tab_handle());
  ASSERT_FALSE(actor_surface_handle.is_null());

  EXPECT_EQ(ActorSurfaceHandle::From(web_contents1_.get()),
            actor_surface_handle);

  // Once the surface is gone, the WebContents no longer maps to it.
  registry_->OnTabWillBeDestroyed(tab_handle());
  EXPECT_TRUE(ActorSurfaceHandle::From(web_contents1_.get()).is_null());
}

TEST_F(ActorSurfaceRegistryTest, FromWebContentsReturnsHeadlessSurfaceHandle) {
  ActorSurface* surface = registry_->CreateHeadlessWebContents(TestPassKey());
  ASSERT_TRUE(surface);

  EXPECT_EQ(ActorSurfaceHandle::From(surface->GetWebContents()),
            surface->GetHandle());
}

TEST_F(ActorSurfaceRegistryTest, FromWebContentsReturnsNullWithoutSurface) {
  EXPECT_TRUE(
      ActorSurfaceHandle::From(static_cast<content::WebContents*>(nullptr))
          .is_null());
  // `web_contents1_` doesn't back any surface yet.
  EXPECT_TRUE(ActorSurfaceHandle::From(web_contents1_.get()).is_null());
}

}  // namespace
}  // namespace actor

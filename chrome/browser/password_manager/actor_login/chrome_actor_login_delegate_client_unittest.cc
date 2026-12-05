// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/actor_login/chrome_actor_login_delegate_client.h"

#include <memory>

#include "base/check.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_surface_tab_helper.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/test_support/mock_glic_instance.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/fake_profile_manager.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_test_helper.h"
#else
#include "chrome/browser/tab_list/mock_tab_list_interface.h"  // nogncheck
#endif

namespace actor_login {
namespace {

using ::testing::NiceMock;
using ::testing::Return;
using ::testing::ReturnRef;

#if BUILDFLAG(IS_ANDROID)
class FakeBaseWindow : public ui::MockBaseWindow {
 public:
  using ui::MockBaseWindow::gmock_IsActive;
  bool CanResize(ui::WindowResizePrecheckResult&) const override {
    return true;
  }
};

class FakeTabModel : public TestTabModel {
 public:
  explicit FakeTabModel(Profile* profile) : TestTabModel(profile) {}
  void SetActiveTab(tabs::TabInterface* tab) { active_tab_ = tab; }
  tabs::TabInterface* GetActiveTab() override { return active_tab_; }

 private:
  raw_ptr<tabs::TabInterface> active_tab_ = nullptr;
};
#endif

class ChromeActorLoginDelegateClientTest
    : public ChromeRenderViewHostTestHarness {
 public:
  ChromeActorLoginDelegateClientTest() = default;
  ~ChromeActorLoginDelegateClientTest() override = default;

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return {
        TestingProfile::TestingFactory{
            glic::GlicKeyedServiceFactory::GetInstance(),
            base::BindRepeating(
                &ChromeActorLoginDelegateClientTest::CreateMockGlicService,
                base::Unretained(
                    const_cast<ChromeActorLoginDelegateClientTest*>(this)))},
        TestingProfile::TestingFactory{
            actor::ActorKeyedServiceFactory::GetInstance(),
            base::BindRepeating(
                &ChromeActorLoginDelegateClientTest::CreateFakeActorService)},
    };
  }

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    TestingBrowserProcess::GetGlobal()->SetProfileManager(
        std::make_unique<FakeProfileManager>(temp_dir_.GetPath()));
    ChromeRenderViewHostTestHarness::SetUp();
    actor_service_ = static_cast<actor::ActorKeyedServiceFake*>(
        actor::ActorKeyedServiceFactory::GetActorKeyedService(profile()));

    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                         &mock_tab_);
    ON_CALL(mock_tab_, GetContents()).WillByDefault(Return(web_contents()));
    ON_CALL(mock_tab_, GetProfile()).WillByDefault(Return(profile()));
    ON_CALL(mock_tab_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(tab_unowned_user_data_host_));
    ON_CALL(mock_tab_, GetBrowserWindowInterface())
        .WillByDefault(Return(&mock_browser_window_));
    ON_CALL(mock_browser_window_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(unowned_user_data_host_));

#if BUILDFLAG(IS_ANDROID)
    ON_CALL(mock_browser_window_, GetWindow())
        .WillByDefault(Return(&mock_base_window_));
#endif

    actor_surface_tab_helper_ =
        std::make_unique<actor::ActorSurfaceTabHelper>(mock_tab_);
    ChromeActorLoginDelegateClient::CreateForWebContents(web_contents());
  }

  void TearDown() override {
    if (actor_service_) {
      actor_service_->ResetForTesting();
    }
    actor_surface_tab_helper_.reset();
    actor_service_ = nullptr;
    mock_glic_service_ = nullptr;
    ChromeRenderViewHostTestHarness::TearDown();
    TestingBrowserProcess::GetGlobal()->SetProfileManager(nullptr);
  }

  std::unique_ptr<KeyedService> CreateMockGlicService(
      content::BrowserContext* context) {
    Profile* p = Profile::FromBrowserContext(context);
    auto service = std::make_unique<NiceMock<glic::MockGlicKeyedService>>(
        context, IdentityManagerFactory::GetForProfile(p),
        TestingBrowserProcess::GetGlobal()->profile_manager(),
        &glic_profile_manager_,
        /*contextual_cueing_service=*/nullptr,
        /*actor_keyed_service=*/nullptr);
    mock_glic_service_ = service.get();
    return service;
  }

  static std::unique_ptr<KeyedService> CreateFakeActorService(
      content::BrowserContext* context) {
    return std::make_unique<actor::ActorKeyedServiceFake>(
        Profile::FromBrowserContext(context));
  }

  actor::TaskId StartActingTaskOnMockTab(
      const actor::TaskSourceInfo& source_info =
          actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kGlic,
                                std::nullopt)) {
    actor::TaskId task_id = actor_service_->CreateTaskForTesting(source_info);
    actor::ActorTask* task = actor_service_->GetTask(task_id);
    CHECK(task);
    actor::AddTabToTask(mock_tab_, *task);
    return task_id;
  }

  ChromeActorLoginDelegateClient* client() {
    return ChromeActorLoginDelegateClient::FromWebContents(web_contents());
  }

 protected:
  base::ScopedTempDir temp_dir_;
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting
      scoped_glic_bypass_;
  glic::GlicProfileManager glic_profile_manager_;
  base::test::ScopedFeatureList feature_list_;
  tabs::MockTabInterface mock_tab_;
  ui::UnownedUserDataHost tab_unowned_user_data_host_;
  std::unique_ptr<actor::ActorSurfaceTabHelper> actor_surface_tab_helper_;
  NiceMock<MockBrowserWindowInterface> mock_browser_window_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  raw_ptr<glic::MockGlicKeyedService> mock_glic_service_ = nullptr;
  raw_ptr<actor::ActorKeyedServiceFake> actor_service_ = nullptr;
#if BUILDFLAG(IS_ANDROID)
  NiceMock<FakeBaseWindow> mock_base_window_;
#endif
};

// A headless actor page has no tab, so its task is never in focus.
TEST_F(ChromeActorLoginDelegateClientTest, NoTab_NotInFocus) {
  std::unique_ptr<content::WebContents> headless_contents =
      CreateTestWebContents();
  ChromeActorLoginDelegateClient::CreateForWebContents(headless_contents.get());

  EXPECT_FALSE(
      ChromeActorLoginDelegateClient::FromWebContents(headless_contents.get())
          ->IsTaskInFocus());
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(ChromeActorLoginDelegateClientTest,
       Android_FeatureDisabled_TabActivated) {
  feature_list_.InitAndDisableFeature(
      password_manager::features::kBiometricTouchToFill);
  EXPECT_CALL(mock_tab_, IsActivated()).WillOnce(Return(true));

  EXPECT_TRUE(client()->IsTaskInFocus());
}

TEST_F(ChromeActorLoginDelegateClientTest,
       Android_FeatureDisabled_TabNotActivated) {
  feature_list_.InitAndDisableFeature(
      password_manager::features::kBiometricTouchToFill);
  actor::TaskId task_id = StartActingTaskOnMockTab();
  EXPECT_CALL(mock_tab_, IsActivated()).WillOnce(Return(false));

  tabs::MockTabInterface other_tab;
  FakeTabModel tab_model(profile());
  tab_model.SetIsActiveModel(true);
  tab_model.SetActiveTab(&other_tab);
  ui::ScopedUnownedUserData<TabListInterface> scoped_tab_list(
      mock_browser_window_.GetUnownedUserDataHost(), tab_model);

  EXPECT_CALL(mock_glic_service_->mock_coordinator(),
              GetInstanceForTaskId(task_id.value()))
      .WillOnce(Return(nullptr));
  EXPECT_CALL(mock_glic_service_->mock_coordinator(),
              GetInstanceForTab(&other_tab))
      .Times(0);

  EXPECT_FALSE(client()->IsTaskInFocus());
}

TEST_F(ChromeActorLoginDelegateClientTest, Android_WindowNotActive) {
  feature_list_.InitAndEnableFeature(
      password_manager::features::kBiometricTouchToFill);
  EXPECT_CALL(mock_base_window_, IsActive()).WillOnce(Return(false));

  EXPECT_FALSE(client()->IsTaskInFocus());
}

TEST_F(ChromeActorLoginDelegateClientTest, Android_NoTabList) {
  feature_list_.InitAndEnableFeature(
      password_manager::features::kBiometricTouchToFill);
  EXPECT_CALL(mock_base_window_, IsActive()).WillOnce(Return(true));

  EXPECT_FALSE(client()->IsTaskInFocus());
}

TEST_F(ChromeActorLoginDelegateClientTest, Android_TabModelNotActiveModel) {
  feature_list_.InitAndEnableFeature(
      password_manager::features::kBiometricTouchToFill);
  EXPECT_CALL(mock_base_window_, IsActive()).WillOnce(Return(true));

  FakeTabModel tab_model(profile());
  tab_model.SetIsActiveModel(false);
  ui::ScopedUnownedUserData<TabListInterface> scoped_tab_list(
      mock_browser_window_.GetUnownedUserDataHost(), tab_model);

  EXPECT_FALSE(client()->IsTaskInFocus());
}

TEST_F(ChromeActorLoginDelegateClientTest, Android_ActiveTabMatches) {
  feature_list_.InitAndEnableFeature(
      password_manager::features::kBiometricTouchToFill);
  EXPECT_CALL(mock_base_window_, IsActive()).WillOnce(Return(true));

  FakeTabModel tab_model(profile());
  tab_model.SetIsActiveModel(true);
  tab_model.SetActiveTab(&mock_tab_);
  ui::ScopedUnownedUserData<TabListInterface> scoped_tab_list(
      mock_browser_window_.GetUnownedUserDataHost(), tab_model);

  EXPECT_TRUE(client()->IsTaskInFocus());
}

TEST_F(ChromeActorLoginDelegateClientTest,
       Android_ActiveTabDoesNotMatch_NoGlic) {
  feature_list_.InitAndEnableFeature(
      password_manager::features::kBiometricTouchToFill);
  actor::TaskId task_id = StartActingTaskOnMockTab();
  EXPECT_CALL(mock_base_window_, IsActive()).WillOnce(Return(true));

  tabs::MockTabInterface other_tab;
  FakeTabModel tab_model(profile());
  tab_model.SetIsActiveModel(true);
  tab_model.SetActiveTab(&other_tab);
  ui::ScopedUnownedUserData<TabListInterface> scoped_tab_list(
      mock_browser_window_.GetUnownedUserDataHost(), tab_model);

  EXPECT_CALL(mock_glic_service_->mock_coordinator(),
              GetInstanceForTaskId(task_id.value()))
      .WillOnce(Return(nullptr));
  EXPECT_CALL(mock_glic_service_->mock_coordinator(),
              GetInstanceForTab(&other_tab))
      .Times(0);

  EXPECT_FALSE(client()->IsTaskInFocus());
}

TEST_F(ChromeActorLoginDelegateClientTest,
       Android_ActiveTabDoesNotMatch_ShowingInGlic) {
  feature_list_.InitAndEnableFeature(
      password_manager::features::kBiometricTouchToFill);
  actor::TaskId task_id = StartActingTaskOnMockTab();
  EXPECT_CALL(mock_base_window_, IsActive()).WillOnce(Return(true));

  tabs::MockTabInterface other_tab;
  FakeTabModel tab_model(profile());
  tab_model.SetIsActiveModel(true);
  tab_model.SetActiveTab(&other_tab);
  ui::ScopedUnownedUserData<TabListInterface> scoped_tab_list(
      mock_browser_window_.GetUnownedUserDataHost(), tab_model);

  NiceMock<glic::MockGlicInstance> mock_glic_instance;
  EXPECT_CALL(mock_glic_service_->mock_coordinator(),
              GetInstanceForTaskId(task_id.value()))
      .WillOnce(Return(&mock_glic_instance));
  EXPECT_CALL(mock_glic_service_->mock_coordinator(),
              GetInstanceForTab(&other_tab))
      .WillOnce(Return(&mock_glic_instance));
  EXPECT_CALL(mock_glic_instance, IsShowing()).WillOnce(Return(true));

  EXPECT_TRUE(client()->IsTaskInFocus());
}
#else
TEST_F(ChromeActorLoginDelegateClientTest, Desktop_NoBrowserWindow_NotInFocus) {
  EXPECT_CALL(mock_tab_, GetBrowserWindowInterface()).WillOnce(Return(nullptr));

  EXPECT_FALSE(client()->IsTaskInFocus());
}

TEST_F(ChromeActorLoginDelegateClientTest, Desktop_WindowNotActive_NotInFocus) {
  EXPECT_CALL(mock_browser_window_, IsActive()).WillOnce(Return(false));

  EXPECT_FALSE(client()->IsTaskInFocus());
}

TEST_F(ChromeActorLoginDelegateClientTest, Desktop_TabActivated_InFocus) {
  EXPECT_CALL(mock_browser_window_, IsActive()).WillOnce(Return(true));
  EXPECT_CALL(mock_tab_, IsActivated()).WillOnce(Return(true));

  EXPECT_TRUE(client()->IsTaskInFocus());
}

TEST_F(ChromeActorLoginDelegateClientTest,
       Desktop_TabNotActivated_NoActingTask_NotInFocus) {
  EXPECT_CALL(mock_browser_window_, IsActive()).WillOnce(Return(true));
  EXPECT_CALL(mock_tab_, IsActivated()).WillOnce(Return(false));

  EXPECT_FALSE(client()->IsTaskInFocus());
}

TEST_F(ChromeActorLoginDelegateClientTest,
       Desktop_TabNotActivated_UnrelatedGlicInstanceOnTab_NotInFocus) {
  actor::TaskId task_id = StartActingTaskOnMockTab(actor::TaskSourceInfo(
      actor::TaskSourceInfo::Client::kBrowserActuator, std::nullopt));
  EXPECT_CALL(mock_browser_window_, IsActive()).WillOnce(Return(true));
  EXPECT_CALL(mock_tab_, IsActivated()).WillOnce(Return(false));

  tabs::MockTabInterface other_tab;
  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetActiveTab()).WillByDefault(Return(&other_tab));
  ui::ScopedUnownedUserData<TabListInterface> scoped_tab_list(
      mock_browser_window_.GetUnownedUserDataHost(), mock_tab_list);

  NiceMock<glic::MockGlicInstance> unrelated_instance;
  ON_CALL(unrelated_instance, IsShowing()).WillByDefault(Return(true));
  ON_CALL(*mock_glic_service_, GetInstanceForTab(&mock_tab_))
      .WillByDefault(Return(&unrelated_instance));
  ON_CALL(mock_glic_service_->mock_coordinator(), GetInstanceForTab(&other_tab))
      .WillByDefault(Return(&unrelated_instance));

  EXPECT_CALL(mock_glic_service_->mock_coordinator(),
              GetInstanceForTaskId(task_id.value()))
      .WillOnce(Return(nullptr));

  EXPECT_FALSE(client()->IsTaskInFocus());
}

TEST_F(ChromeActorLoginDelegateClientTest,
       Desktop_TabNotActivated_TaskOwnedGlicInstanceShowing_InFocus) {
  actor::TaskId task_id = StartActingTaskOnMockTab();
  EXPECT_CALL(mock_browser_window_, IsActive()).WillOnce(Return(true));
  EXPECT_CALL(mock_tab_, IsActivated()).WillOnce(Return(false));

  tabs::MockTabInterface other_tab;
  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetActiveTab()).WillByDefault(Return(&other_tab));
  ui::ScopedUnownedUserData<TabListInterface> scoped_tab_list(
      mock_browser_window_.GetUnownedUserDataHost(), mock_tab_list);

  NiceMock<glic::MockGlicInstance> mock_glic_instance;
  EXPECT_CALL(mock_glic_service_->mock_coordinator(),
              GetInstanceForTaskId(task_id.value()))
      .WillOnce(Return(&mock_glic_instance));
  EXPECT_CALL(mock_glic_service_->mock_coordinator(),
              GetInstanceForTab(&other_tab))
      .WillOnce(Return(&mock_glic_instance));
  EXPECT_CALL(mock_glic_instance, IsShowing()).WillOnce(Return(true));

  EXPECT_TRUE(client()->IsTaskInFocus());
}

TEST_F(ChromeActorLoginDelegateClientTest,
       Desktop_TabNotActivated_TaskOwnedGlicInstanceNotShowing_NotInFocus) {
  actor::TaskId task_id = StartActingTaskOnMockTab();
  EXPECT_CALL(mock_browser_window_, IsActive()).WillOnce(Return(true));
  EXPECT_CALL(mock_tab_, IsActivated()).WillOnce(Return(false));

  tabs::MockTabInterface other_tab;
  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetActiveTab()).WillByDefault(Return(&other_tab));
  ui::ScopedUnownedUserData<TabListInterface> scoped_tab_list(
      mock_browser_window_.GetUnownedUserDataHost(), mock_tab_list);

  NiceMock<glic::MockGlicInstance> mock_glic_instance;
  EXPECT_CALL(mock_glic_service_->mock_coordinator(),
              GetInstanceForTaskId(task_id.value()))
      .WillOnce(Return(&mock_glic_instance));
  EXPECT_CALL(mock_glic_service_->mock_coordinator(),
              GetInstanceForTab(&other_tab))
      .WillOnce(Return(&mock_glic_instance));
  EXPECT_CALL(mock_glic_instance, IsShowing()).WillOnce(Return(false));

  EXPECT_FALSE(client()->IsTaskInFocus());
}

TEST_F(ChromeActorLoginDelegateClientTest,
       Desktop_TabNotActivated_GeminiConversationShowingInGlic_InFocus) {
  actor::TaskId task_id = StartActingTaskOnMockTab(actor::TaskSourceInfo(
      actor::TaskSourceInfo::Client::kBrowserActuator, std::nullopt,
      actor::TaskSourceInfo::Conversation{
          actor::TaskSourceInfo::Conversation::Provider::kGemini, "conv-123"}));
  EXPECT_CALL(mock_browser_window_, IsActive()).WillOnce(Return(true));
  EXPECT_CALL(mock_tab_, IsActivated()).WillOnce(Return(false));

  tabs::MockTabInterface other_tab;
  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetActiveTab()).WillByDefault(Return(&other_tab));
  ui::ScopedUnownedUserData<TabListInterface> scoped_tab_list(
      mock_browser_window_.GetUnownedUserDataHost(), mock_tab_list);

  NiceMock<glic::MockGlicInstance> mock_glic_instance;
  EXPECT_CALL(mock_glic_service_->mock_coordinator(),
              GetInstanceForTaskId(task_id.value()))
      .WillOnce(Return(nullptr));
  EXPECT_CALL(mock_glic_service_->mock_coordinator(),
              GetInstanceForConversationId("conv-123"))
      .WillOnce(Return(&mock_glic_instance));
  EXPECT_CALL(mock_glic_service_->mock_coordinator(),
              GetInstanceForTab(&other_tab))
      .WillOnce(Return(&mock_glic_instance));
  EXPECT_CALL(mock_glic_instance, IsShowing()).WillOnce(Return(true));

  EXPECT_TRUE(client()->IsTaskInFocus());
}

TEST_F(ChromeActorLoginDelegateClientTest,
       Desktop_TabNotActivated_TaskOwnedGlicInstanceMismatch_NotInFocus) {
  actor::TaskId task_id = StartActingTaskOnMockTab();
  EXPECT_CALL(mock_browser_window_, IsActive()).WillOnce(Return(true));
  EXPECT_CALL(mock_tab_, IsActivated()).WillOnce(Return(false));

  tabs::MockTabInterface other_tab;
  NiceMock<MockTabListInterface> mock_tab_list;
  ON_CALL(mock_tab_list, GetActiveTab()).WillByDefault(Return(&other_tab));
  ui::ScopedUnownedUserData<TabListInterface> scoped_tab_list(
      mock_browser_window_.GetUnownedUserDataHost(), mock_tab_list);

  NiceMock<glic::MockGlicInstance> task_glic_instance;
  NiceMock<glic::MockGlicInstance> active_tab_glic_instance;
  EXPECT_CALL(mock_glic_service_->mock_coordinator(),
              GetInstanceForTaskId(task_id.value()))
      .WillOnce(Return(&task_glic_instance));
  EXPECT_CALL(mock_glic_service_->mock_coordinator(),
              GetInstanceForTab(&other_tab))
      .WillOnce(Return(&active_tab_glic_instance));

  EXPECT_FALSE(client()->IsTaskInFocus());
}

class ChromeActorLoginDelegateClientNoGlicTest
    : public ChromeActorLoginDelegateClientTest {
 public:
  TestingProfile::TestingFactories GetTestingFactories() const override {
    return {
        TestingProfile::TestingFactory{
            glic::GlicKeyedServiceFactory::GetInstance(),
            base::BindRepeating(
                [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
                  return nullptr;
                })},
        TestingProfile::TestingFactory{
            actor::ActorKeyedServiceFactory::GetInstance(),
            base::BindRepeating(
                &ChromeActorLoginDelegateClientTest::CreateFakeActorService)},
    };
  }
};

TEST_F(ChromeActorLoginDelegateClientNoGlicTest,
       Desktop_TabNotActivated_NullGlicService_NotInFocus) {
  EXPECT_CALL(mock_browser_window_, IsActive()).WillOnce(Return(true));
  EXPECT_CALL(mock_tab_, IsActivated()).WillOnce(Return(false));

  EXPECT_FALSE(client()->IsTaskInFocus());
}
#endif

}  // namespace
}  // namespace actor_login

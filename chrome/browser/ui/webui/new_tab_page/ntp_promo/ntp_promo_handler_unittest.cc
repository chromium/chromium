// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_page/ntp_promo/ntp_promo_handler.h"

#include <string>
#include <vector>

#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/ui/webui/new_tab_page/ntp_promo/ntp_promo.mojom.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/prefs/testing_pref_service.h"
#include "components/user_education/common/ntp_promo/ntp_promo_controller.h"
#include "components/user_education/common/ntp_promo/ntp_promo_identifier.h"
#include "components/user_education/common/ntp_promo/ntp_promo_registry.h"
#include "components/user_education/common/ntp_promo/ntp_promo_specification.h"
#include "components/user_education/common/user_education_context.h"
#include "components/user_education/common/user_education_features.h"
#include "components/user_education/test/mock_user_education_context.h"
#include "components/user_education/test/test_user_education_storage_service.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

constexpr user_education::NtpPromoIdentifier kPromo1Id = "promo 1";
constexpr std::string_view kPromo1Icon = "promo 1 icon";
constexpr std::string_view kPromo1Text = "promo 1 text";
constexpr std::string_view kPromo1Button = "promo 1 button";

class MockClient : public ntp_promo::mojom::NtpPromoClient {
 public:
  MockClient() = default;
  ~MockClient() override = default;

  mojo::PendingRemote<ntp_promo::mojom::NtpPromoClient> BindAndGetRemote() {
    DCHECK(!receiver_.is_bound());
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  MOCK_METHOD(void,
              SetPromo,
              (const std::optional<user_education::NtpShowablePromo>&));

 private:
  mojo::Receiver<ntp_promo::mojom::NtpPromoClient> receiver_{this};
};

class MockController : public user_education::NtpPromoController {
 public:
  using user_education::NtpPromoController::NtpPromoController;
  ~MockController() override = default;

  MOCK_METHOD(bool,
              HasShowablePromo,
              (const user_education::UserEducationContextPtr&));
  MOCK_METHOD(std::optional<user_education::NtpShowablePromo>,
              GenerateShowablePromo,
              (const user_education::UserEducationContextPtr&));
  MOCK_METHOD(void, OnPromoShown, (const user_education::NtpPromoIdentifier&));
  MOCK_METHOD(void,
              OnPromoDismissed,
              (const user_education::NtpPromoIdentifier&));
  MOCK_METHOD(void,
              OnPromoClicked,
              (user_education::NtpPromoIdentifier,
               const user_education::UserEducationContextPtr&));
};

class TestNtpPromoHandler : public NtpPromoHandler {
 public:
  TestNtpPromoHandler(
      mojo::PendingRemote<ntp_promo::mojom::NtpPromoClient> pending_client,
      mojo::PendingReceiver<ntp_promo::mojom::NtpPromoHandler> pending_handler,
      const user_education::UserEducationContextPtr& ue_context,
      user_education::NtpPromoController* promo_controller)
      : NtpPromoHandler(std::move(pending_client),
                        std::move(pending_handler),
                        /*web_contents=*/nullptr,
                        promo_controller),
        ue_context_(ue_context) {}
  ~TestNtpPromoHandler() override = default;

 protected:
  user_education::UserEducationContextPtr GetContext() const override {
    return ue_context_;
  }

 private:
  const user_education::UserEducationContextPtr ue_context_;
};

}  // namespace

class NtpPromoHandlerTest : public testing::Test {
 public:
  NtpPromoHandlerTest() = default;
  ~NtpPromoHandlerTest() override = default;

  MockController& mock_controller() { return mock_controller_; }
  MockClient& mock_client() { return mock_client_; }
  NtpPromoHandler& handler() { return *handler_; }
  const scoped_refptr<user_education::UserEducationContext>& mock_context() {
    return mock_context_;
  }

  std::optional<user_education::NtpShowablePromo> GetShowablePromo() {
    return user_education::NtpShowablePromo(kPromo1Id, kPromo1Icon, kPromo1Text,
                                            kPromo1Button);
  }

  void VerifyShowablePromo(
      const std::optional<user_education::NtpShowablePromo>& promo) {
    ASSERT_TRUE(promo.has_value());
    EXPECT_EQ(kPromo1Id, promo->id);
    EXPECT_EQ(kPromo1Icon, promo->icon_name);
    EXPECT_EQ(kPromo1Text, promo->body_text);
    EXPECT_EQ(kPromo1Button, promo->action_button_text);
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler test_enabler_;
  user_education::NtpPromoRegistry promo_registry_;
  user_education::test::TestUserEducationStorageService storage_service_;
  MockController mock_controller_{promo_registry_, storage_service_,
                                  user_education::NtpPromoControllerParams()};
  MockClient mock_client_;
  scoped_refptr<user_education::UserEducationContext> mock_context_ =
      base::MakeRefCounted<user_education::test::MockUserEducationContext>();
  std::unique_ptr<NtpPromoHandler> handler_ =
      std::make_unique<TestNtpPromoHandler>(
          mock_client_.BindAndGetRemote(),
          mojo::PendingReceiver<ntp_promo::mojom::NtpPromoHandler>(),
          mock_context(),
          &mock_controller_);
};

TEST_F(NtpPromoHandlerTest, PassesOnClick) {
  EXPECT_CALL(mock_controller(), OnPromoClicked(kPromo1Id, mock_context()));
  handler().OnPromoClicked(kPromo1Id);
}

TEST_F(NtpPromoHandlerTest, PassesOnPromoShown) {
  EXPECT_CALL(mock_controller(), OnPromoShown(kPromo1Id));
  handler().OnPromoShown(kPromo1Id);
}

TEST_F(NtpPromoHandlerTest, PassesOnPromoDismissed) {
  EXPECT_CALL(mock_controller(), OnPromoDismissed(kPromo1Id));
  handler().OnPromoDismissed(kPromo1Id);
}

TEST_F(NtpPromoHandlerTest, RespondsToRequest) {
  EXPECT_CALL(mock_controller(), GenerateShowablePromo)
      .WillOnce(testing::Return(GetShowablePromo()));
  std::optional<user_education::NtpShowablePromo> actual_promo;

  // Even in tests, sending to the (mock) client is asynchronous.
  base::RunLoop run_loop;
  EXPECT_CALL(mock_client(), SetPromo)
      .WillOnce(
          [&](const std::optional<user_education::NtpShowablePromo>& promo) {
            actual_promo = promo;
            run_loop.Quit();
          });
  handler().RequestPromos();
  run_loop.Run();

  VerifyShowablePromo(actual_promo);
}

TEST_F(NtpPromoHandlerTest, GetBrowserPromoTypeSimpleWhenPromoShowable) {
  EXPECT_CALL(mock_controller(), HasShowablePromo(mock_context()))
      .WillOnce(testing::Return(true));
  base::test::TestFuture<ntp_promo::mojom::BrowserPromoType> future;
  handler().GetBrowserPromoType(future.GetCallback());
  EXPECT_EQ(ntp_promo::mojom::BrowserPromoType::kSimple, future.Get());
}

TEST_F(NtpPromoHandlerTest, GetBrowserPromoTypeEmptyWhenNoPromoShowable) {
  EXPECT_CALL(mock_controller(), HasShowablePromo(mock_context()))
      .WillOnce(testing::Return(false));
  base::test::TestFuture<ntp_promo::mojom::BrowserPromoType> future;
  handler().GetBrowserPromoType(future.GetCallback());
  EXPECT_EQ(ntp_promo::mojom::BrowserPromoType::kEmpty, future.Get());
}

TEST_F(NtpPromoHandlerTest, GetBrowserPromoTypeDisabledWithoutContext) {
  MockClient client;
  TestNtpPromoHandler handler(
      client.BindAndGetRemote(),
      mojo::PendingReceiver<ntp_promo::mojom::NtpPromoHandler>(),
      /*ue_context=*/nullptr, &mock_controller());
  EXPECT_CALL(mock_controller(), HasShowablePromo).Times(0);
  base::test::TestFuture<ntp_promo::mojom::BrowserPromoType> future;
  handler.GetBrowserPromoType(future.GetCallback());
  EXPECT_EQ(ntp_promo::mojom::BrowserPromoType::kDisabled, future.Get());
}

TEST_F(NtpPromoHandlerTest, GetBrowserPromoTypeDisabledWithoutController) {
  MockClient client;
  TestNtpPromoHandler handler(
      client.BindAndGetRemote(),
      mojo::PendingReceiver<ntp_promo::mojom::NtpPromoHandler>(),
      mock_context(), /*promo_controller=*/nullptr);
  base::test::TestFuture<ntp_promo::mojom::BrowserPromoType> future;
  handler.GetBrowserPromoType(future.GetCallback());
  EXPECT_EQ(ntp_promo::mojom::BrowserPromoType::kDisabled, future.Get());
}

TEST_F(NtpPromoHandlerTest, GetBrowserPromoTypeDisabledByPolicy) {
  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetManagedPref(
      prefs::kPromotionsEnabled, base::Value(false));
  EXPECT_CALL(mock_controller(), HasShowablePromo).Times(0);
  base::test::TestFuture<ntp_promo::mojom::BrowserPromoType> future;
  handler().GetBrowserPromoType(future.GetCallback());
  EXPECT_EQ(ntp_promo::mojom::BrowserPromoType::kDisabled, future.Get());
}

TEST_F(NtpPromoHandlerTest, GetBrowserPromoTypeDisabledWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      user_education::features::kEnableNtpBrowserPromos);
  EXPECT_CALL(mock_controller(), HasShowablePromo).Times(0);
  base::test::TestFuture<ntp_promo::mojom::BrowserPromoType> future;
  handler().GetBrowserPromoType(future.GetCallback());
  EXPECT_EQ(ntp_promo::mojom::BrowserPromoType::kDisabled, future.Get());
}

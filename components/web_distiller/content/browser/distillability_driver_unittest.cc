// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_distiller/content/browser/distillability_driver.h"

#include <optional>
#include <vector>

#include "build/build_config.h"
#include "components/web_distiller/content/browser/distillable_page_utils.h"
#include "components/web_distiller/content/common/mojom/distillability_service.mojom.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/mock_callback.h"
#endif

namespace web_distiller {
namespace {

using ::testing::ElementsAre;
using ::testing::FieldsAre;
using ::testing::IsEmpty;
using ::testing::Optional;
#if !BUILDFLAG(IS_ANDROID)
using ::testing::Return;
#endif

constexpr char kArticleUrl[] = "https://example.com/article";

auto ResultIs(const GURL& url,
              bool is_distillable,
              bool is_last,
              bool is_long_article,
              bool is_mobile_friendly) {
  return FieldsAre(url, is_distillable, is_last, is_long_article,
                   is_mobile_friendly);
}

class RecordingDistillabilityObserver : public DistillabilityObserver {
 public:
  void OnResult(const DistillabilityResult& result) override {
    results_.push_back(result);
  }

  const std::vector<DistillabilityResult>& results() const { return results_; }

 private:
  std::vector<DistillabilityResult> results_;
};

class DistillabilityDriverTest : public content::RenderViewHostTestHarness {
 public:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL(kArticleUrl));
    DistillabilityDriver::CreateForWebContents(web_contents());
  }

 protected:
  DistillabilityDriver* driver() {
    return DistillabilityDriver::FromWebContents(web_contents());
  }

  void AllowSecureCheck() {
#if !BUILDFLAG(IS_ANDROID)
    driver()->SetIsSecureCallback(
        base::BindRepeating([](content::WebContents*) { return true; }));
#endif
  }

  mojo::Remote<mojom::DistillabilityService> BindService() {
    mojo::Remote<mojom::DistillabilityService> remote;
    driver()->CreateDistillabilityService(remote.BindNewPipeAndPassReceiver());
    return remote;
  }
};

TEST_F(DistillabilityDriverTest,
       NotifyIsDistillableForwardsAllFieldsToObservers) {
  RecordingDistillabilityObserver observer;
  AddObserver(web_contents(), &observer);
  AllowSecureCheck();

  mojo::Remote<mojom::DistillabilityService> remote = BindService();

  remote->NotifyIsDistillable(/*page_is_distillable=*/true,
                              /*is_last_update=*/false,
                              /*is_long_article=*/true,
                              /*is_mobile_friendly=*/false);
  remote.FlushForTesting();

  const auto first_notification =
      ResultIs(GURL(), /*is_distillable=*/true, /*is_last=*/false,
               /*is_long_article=*/true, /*is_mobile_friendly=*/false);
  EXPECT_THAT(observer.results(), ElementsAre(first_notification));
  EXPECT_THAT(driver()->GetLatestResult(),
              Optional(ResultIs(GURL(kArticleUrl), /*is_distillable=*/true,
                                /*is_last=*/false, /*is_long_article=*/true,
                                /*is_mobile_friendly=*/false)));

  remote->NotifyIsDistillable(/*page_is_distillable=*/false,
                              /*is_last_update=*/true,
                              /*is_long_article=*/false,
                              /*is_mobile_friendly=*/true);
  remote.FlushForTesting();

  const auto second_notification =
      ResultIs(GURL(), /*is_distillable=*/false, /*is_last=*/true,
               /*is_long_article=*/false, /*is_mobile_friendly=*/true);
  EXPECT_THAT(observer.results(),
              ElementsAre(first_notification, second_notification));
  EXPECT_THAT(driver()->GetLatestResult(),
              Optional(ResultIs(GURL(kArticleUrl), /*is_distillable=*/false,
                                /*is_last=*/true, /*is_long_article=*/false,
                                /*is_mobile_friendly=*/true)));

  RemoveObserver(web_contents(), &observer);
}

TEST_F(DistillabilityDriverTest,
       NotifyIsDistillableAfterWebContentsDestroyedIsNoOp) {
  mojo::Remote<mojom::DistillabilityService> remote = BindService();

  DeleteContents();

  remote->NotifyIsDistillable(/*page_is_distillable=*/true,
                              /*is_last_update=*/true,
                              /*is_long_article=*/true,
                              /*is_mobile_friendly=*/true);
  remote.FlushForTesting();

  EXPECT_TRUE(remote.is_connected());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(DistillabilityDriverTest,
       DowngradesDistillableResultWhenSecureCallbackUnset) {
  RecordingDistillabilityObserver observer;
  AddObserver(web_contents(), &observer);

  mojo::Remote<mojom::DistillabilityService> remote = BindService();
  remote->NotifyIsDistillable(/*page_is_distillable=*/true,
                              /*is_last_update=*/true,
                              /*is_long_article=*/true,
                              /*is_mobile_friendly=*/false);
  remote.FlushForTesting();

  const auto downgraded_result =
      ResultIs(GURL(), /*is_distillable=*/false, /*is_last=*/true,
               /*is_long_article=*/true, /*is_mobile_friendly=*/false);
  EXPECT_THAT(observer.results(), ElementsAre(downgraded_result));
  EXPECT_THAT(driver()->GetLatestResult(), Optional(downgraded_result));

  // Downgraded results must not be cached in page data.
  driver()->PrimaryPageChanged(web_contents()->GetPrimaryPage());
  EXPECT_EQ(1u, observer.results().size());

  RemoveObserver(web_contents(), &observer);
}

TEST_F(DistillabilityDriverTest, SecureCallbackGatesDistillabilityAndCaching) {
  RecordingDistillabilityObserver observer;
  AddObserver(web_contents(), &observer);

  base::MockCallback<base::RepeatingCallback<bool(content::WebContents*)>>
      is_secure_callback;
  driver()->SetIsSecureCallback(is_secure_callback.Get());

  EXPECT_CALL(is_secure_callback, Run(web_contents())).WillOnce(Return(false));

  mojo::Remote<mojom::DistillabilityService> remote = BindService();
  remote->NotifyIsDistillable(/*page_is_distillable=*/true,
                              /*is_last_update=*/false,
                              /*is_long_article=*/true,
                              /*is_mobile_friendly=*/true);
  remote.FlushForTesting();

  const auto downgraded_result =
      ResultIs(GURL(), /*is_distillable=*/false, /*is_last=*/false,
               /*is_long_article=*/true, /*is_mobile_friendly=*/true);
  EXPECT_THAT(observer.results(), ElementsAre(downgraded_result));

  // Downgraded results must not be cached in page data.
  driver()->PrimaryPageChanged(web_contents()->GetPrimaryPage());
  EXPECT_EQ(1u, observer.results().size());

  EXPECT_CALL(is_secure_callback, Run(web_contents())).WillOnce(Return(true));

  remote->NotifyIsDistillable(/*page_is_distillable=*/true,
                              /*is_last_update=*/true,
                              /*is_long_article=*/true,
                              /*is_mobile_friendly=*/false);
  remote.FlushForTesting();

  const auto allowed_notification =
      ResultIs(GURL(), /*is_distillable=*/true, /*is_last=*/true,
               /*is_long_article=*/true, /*is_mobile_friendly=*/false);
  EXPECT_THAT(observer.results(),
              ElementsAre(downgraded_result, allowed_notification));
  EXPECT_THAT(driver()->GetLatestResult(),
              Optional(ResultIs(GURL(kArticleUrl), /*is_distillable=*/true,
                                /*is_last=*/true, /*is_long_article=*/true,
                                /*is_mobile_friendly=*/false)));

  driver()->SetIsSecureCallback(base::NullCallback());
  RemoveObserver(web_contents(), &observer);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(DistillabilityDriverTest, PrimaryPageChangedReplaysCachedResult) {
  RecordingDistillabilityObserver observer;
  AddObserver(web_contents(), &observer);

  // Before any result is cached, PrimaryPageChanged is a no-op.
  driver()->PrimaryPageChanged(web_contents()->GetPrimaryPage());
  EXPECT_THAT(observer.results(), IsEmpty());

  AllowSecureCheck();

  mojo::Remote<mojom::DistillabilityService> remote = BindService();
  remote->NotifyIsDistillable(/*page_is_distillable=*/true,
                              /*is_last_update=*/true,
                              /*is_long_article=*/false,
                              /*is_mobile_friendly=*/true);
  remote.FlushForTesting();

  const auto initial_notification =
      ResultIs(GURL(), /*is_distillable=*/true, /*is_last=*/true,
               /*is_long_article=*/false, /*is_mobile_friendly=*/true);
  EXPECT_THAT(observer.results(), ElementsAre(initial_notification));

  driver()->PrimaryPageChanged(web_contents()->GetPrimaryPage());
  EXPECT_THAT(observer.results(),
              ElementsAre(initial_notification,
                          ResultIs(GURL(kArticleUrl), /*is_distillable=*/true,
                                   /*is_last=*/true, /*is_long_article=*/false,
                                   /*is_mobile_friendly=*/true)));

  // Navigating to a fresh page without cached page data does not notify.
  NavigateAndCommit(GURL("https://example.com/other"));
  EXPECT_EQ(2u, observer.results().size());

  RemoveObserver(web_contents(), &observer);
}

TEST_F(DistillabilityDriverTest, RemovedObserverNotNotified) {
  RecordingDistillabilityObserver observer1;
  RecordingDistillabilityObserver observer2;
  AddObserver(web_contents(), &observer1);
  AddObserver(web_contents(), &observer2);
  RemoveObserver(web_contents(), &observer1);

  mojo::Remote<mojom::DistillabilityService> remote = BindService();
  remote->NotifyIsDistillable(/*page_is_distillable=*/false,
                              /*is_last_update=*/true,
                              /*is_long_article=*/false,
                              /*is_mobile_friendly=*/false);
  remote.FlushForTesting();

  EXPECT_THAT(observer1.results(), IsEmpty());
  EXPECT_THAT(observer2.results(),
              ElementsAre(ResultIs(GURL(), /*is_distillable=*/false,
                                   /*is_last=*/true, /*is_long_article=*/false,
                                   /*is_mobile_friendly=*/false)));

  RemoveObserver(web_contents(), &observer2);
}

}  // namespace
}  // namespace web_distiller

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_utils.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "build/branding_buildflags.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/search_engines/search_engines_test_environment.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/ui_base_features.h"
#include "url/gurl.h"

namespace {

using testing::ElementsAre;
using testing::IsEmpty;

class RecordingWebContentsDelegate : public content::WebContentsDelegate {
 public:
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override {
    opened_urls_.push_back(params.url);
    received_callbacks_.push_back(std::move(navigation_handle_callback));
    if (on_open_url_) {
      std::move(on_open_url_).Run();
    }
    return source;
  }

  void set_on_open_url(base::OnceClosure on_open_url) {
    on_open_url_ = std::move(on_open_url);
  }

  const std::vector<GURL>& opened_urls() const { return opened_urls_; }
  const std::vector<base::OnceCallback<void(content::NavigationHandle&)>>&
  received_callbacks() const {
    return received_callbacks_;
  }

 private:
  base::OnceClosure on_open_url_;
  std::vector<GURL> opened_urls_;
  std::vector<base::OnceCallback<void(content::NavigationHandle&)>>
      received_callbacks_;
};

class OpenUrlAsyncTest : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    web_contents()->SetDelegate(&delegate_);
  }

  void TearDown() override {
    if (web_contents()) {
      web_contents()->SetDelegate(nullptr);
    }
    ChromeRenderViewHostTestHarness::TearDown();
  }

  content::OpenURLParams MakeParams(const char* url) {
    return content::OpenURLParams::CreateBrowserInitiated(
        GURL(url), ui::mojom::WindowOpenDisposition::kCurrentTab,
        ui::PAGE_TRANSITION_LINK);
  }

  // Posts a task to the current sequence and waits for it to run, draining any
  // tasks already queued ahead of it.
  void DrainCurrentSequence() {
    base::test::TestFuture<void> drained;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, drained.GetCallback());
    ASSERT_TRUE(drained.Wait());
  }

  RecordingWebContentsDelegate delegate_;
};

TEST_F(OpenUrlAsyncTest, OpensUrlAsynchronously) {
  OpenUrlAsync(web_contents(), MakeParams("https://example.com/"),
               base::BindOnce([](content::NavigationHandle&) {}));

  EXPECT_THAT(delegate_.opened_urls(), IsEmpty());

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !delegate_.opened_urls().empty(); }));
  EXPECT_THAT(delegate_.opened_urls(),
              ElementsAre(GURL("https://example.com/")));
  ASSERT_EQ(delegate_.received_callbacks().size(), 1u);
  EXPECT_FALSE(delegate_.received_callbacks()[0].is_null());
}

TEST_F(OpenUrlAsyncTest, NullWebContentsDropsCallbackImmediately) {
  bool callback_destroyed = false;
  OpenUrlAsync(nullptr, MakeParams("https://example.com/"),
               base::BindOnce(
                   [](base::ScopedClosureRunner, content::NavigationHandle&) {},
                   base::ScopedClosureRunner(base::BindLambdaForTesting(
                       [&]() { callback_destroyed = true; }))));

  EXPECT_TRUE(callback_destroyed);
  EXPECT_THAT(delegate_.opened_urls(), IsEmpty());
}

// Regression test: callbacks passed to `OpenUrlAsync()` can own objects with
// `raw_ptr`s into `Profile` / `PrefService` (e.g. `InputStateModel`). They must
// be destroyed when `WebContents` is destroyed rather than remaining in the
// task queue past `Profile` teardown.
TEST_F(OpenUrlAsyncTest, CallbackDestroyedWithWebContentsBeforeTaskRuns) {
  struct OwnedResource {
    explicit OwnedResource(int* target, base::OnceClosure on_destroy)
        : target(target), on_destroy(std::move(on_destroy)) {}
    ~OwnedResource() { std::move(on_destroy).Run(); }

    raw_ptr<int> target;
    base::OnceClosure on_destroy;
  };

  auto profile_scoped_value = std::make_unique<int>(42);
  bool callback_destroyed = false;
  auto resource = std::make_unique<OwnedResource>(
      profile_scoped_value.get(),
      base::BindLambdaForTesting([&]() { callback_destroyed = true; }));

  OpenUrlAsync(web_contents(), MakeParams("https://example.com/"),
               base::BindOnce([](std::unique_ptr<OwnedResource>,
                                 content::NavigationHandle&) {},
                              std::move(resource)));
  EXPECT_FALSE(callback_destroyed);

  // Destroying the WebContents must destroy the queued callback immediately,
  // before the posted task runs and before Profile-scoped state is torn down.
  DeleteContents();
  EXPECT_TRUE(callback_destroyed);

  // Simulate Profile/PrefService teardown before the UI task queue drains.
  profile_scoped_value.reset();

  DrainCurrentSequence();
  EXPECT_THAT(delegate_.opened_urls(), IsEmpty());
}

TEST_F(OpenUrlAsyncTest, MultipleQueuedNavigationsRunInOrder) {
  OpenUrlAsync(web_contents(), MakeParams("https://first.example/"),
               base::DoNothing());
  OpenUrlAsync(web_contents(), MakeParams("https://second.example/"),
               base::DoNothing());

  EXPECT_THAT(delegate_.opened_urls(), IsEmpty());

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate_.opened_urls().size() == 2u; }));
  EXPECT_THAT(delegate_.opened_urls(),
              ElementsAre(GURL("https://first.example/"),
                          GURL("https://second.example/")));
}

TEST_F(OpenUrlAsyncTest,
       SecondCallbackDestroyedIfFirstNavigationDestroysWebContents) {
  bool second_callback_destroyed = false;
  delegate_.set_on_open_url(base::BindLambdaForTesting([&]() {
    DeleteContents();
    // Destroying the WebContents inside the first navigation must immediately
    // destroy any remaining queued callbacks.
    EXPECT_TRUE(second_callback_destroyed);
  }));

  OpenUrlAsync(web_contents(), MakeParams("https://first.example/"),
               base::DoNothing());
  OpenUrlAsync(web_contents(), MakeParams("https://second.example/"),
               base::BindOnce(
                   [](base::ScopedClosureRunner, content::NavigationHandle&) {},
                   base::ScopedClosureRunner(base::BindLambdaForTesting(
                       [&]() { second_callback_destroyed = true; }))));

  ASSERT_TRUE(base::test::RunUntil([&]() { return !web_contents(); }));
  EXPECT_TRUE(second_callback_destroyed);

  DrainCurrentSequence();
  EXPECT_THAT(delegate_.opened_urls(),
              ElementsAre(GURL("https://first.example/")));
}

TEST_F(OpenUrlAsyncTest, WebContentsBeingDestroyedDropsCallbackImmediately) {
  class DestroyingObserver : public content::WebContentsObserver {
   public:
    DestroyingObserver(content::WebContents* web_contents,
                       content::OpenURLParams params,
                       bool* observer_ran,
                       bool* callback_destroyed)
        : content::WebContentsObserver(web_contents),
          params_(std::move(params)),
          observer_ran_(observer_ran),
          callback_destroyed_(callback_destroyed) {}

    void RenderFrameDeleted(content::RenderFrameHost* rfh) override {
      if (!web_contents()->IsBeingDestroyed()) {
        return;
      }
      *observer_ran_ = true;
      OpenUrlAsync(
          web_contents(), params_,
          base::BindOnce(
              [](base::ScopedClosureRunner, content::NavigationHandle&) {},
              base::ScopedClosureRunner(base::BindLambdaForTesting(
                  [destroyed = callback_destroyed_]() {
                    *destroyed = true;
                  }))));
    }

   private:
    content::OpenURLParams params_;
    raw_ptr<bool> observer_ran_;
    raw_ptr<bool> callback_destroyed_;
  };

  NavigateAndCommit(GURL("https://example.com/"));

  bool observer_ran = false;
  bool callback_destroyed = false;
  DestroyingObserver observer(web_contents(),
                              MakeParams("https://example.com/"), &observer_ran,
                              &callback_destroyed);

  DeleteContents();
  EXPECT_TRUE(observer_ran);
  EXPECT_TRUE(callback_destroyed);

  DrainCurrentSequence();
  EXPECT_THAT(delegate_.opened_urls(), IsEmpty());
}

TEST(SearchboxUtilsTest, GetDefaultSearchProviderIcon) {
  base::test::TaskEnvironment task_environment;
  const std::string search_loupe =
      features::IsRoundedIconsEnabled()
          ? "//resources/cr_components/searchbox/icons/search_cr23.svg"
          : "//resources/cr_components/searchbox/icons/search_cr23_old.svg";
  EXPECT_EQ(GetDefaultSearchProviderIcon(nullptr, /*is_dark_mode=*/false),
            search_loupe);
  EXPECT_EQ(GetDefaultSearchProviderIcon(nullptr, /*is_dark_mode=*/true),
            search_loupe);

  search_engines::SearchEnginesTestEnvironment search_engines_test_env;
  auto* turl_service = search_engines_test_env.template_url_service();
  ASSERT_TRUE(turl_service);
  turl_service->Load();
  TemplateURLData data;
  data.SetShortName(u"Google");
  data.SetKeyword(u"google.com");
  data.SetURL("https://www.google.com/search?q={searchTerms}");
  turl_service->SetUserSelectedDefaultSearchProvider(
      turl_service->Add(std::make_unique<TemplateURL>(data)));

  // Non-branded builds don't use the Google G icons, and this DSE has no
  // favicon, so the search loupe is used.
  EXPECT_EQ(GetDefaultSearchProviderIcon(turl_service, /*is_dark_mode=*/false),
            BUILDFLAG(GOOGLE_CHROME_BRANDING)
                ? "//resources/cr_components/searchbox/icons/"
                  "google_g_gradient.svg"
                : search_loupe);
  EXPECT_EQ(GetDefaultSearchProviderIcon(turl_service, /*is_dark_mode=*/true),
            BUILDFLAG(GOOGLE_CHROME_BRANDING)
                ? "//resources/cr_components/searchbox/icons/google_g_cr23.svg"
                : search_loupe);
}

}  // namespace

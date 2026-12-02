// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WEB_APPLICATIONS_COMMANDS_WEB_APP_INSTALL_FROM_MIGRATE_FROM_FIELD_COMMAND_UNITTEST_CC_
#define CHROME_BROWSER_WEB_APPLICATIONS_COMMANDS_WEB_APP_INSTALL_FROM_MIGRATE_FROM_FIELD_COMMAND_UNITTEST_CC_

#include "chrome/browser/web_applications/commands/web_app_install_from_migrate_from_field_command.h"

#include <memory>
#include <utility>

#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_future.h"
#include "chrome/browser/web_applications/locks/app_lock.h"
#include "chrome/browser/web_applications/locks/web_app_lock_manager.h"
#include "chrome/browser/web_applications/proto/web_app_install_state.pb.h"
#include "chrome/browser/web_applications/test/fake_web_app_origin_association_manager.h"
#include "chrome/browser/web_applications/test/fake_web_app_provider.h"
#include "chrome/browser/web_applications/test/fake_web_contents_manager.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_test.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "components/webapps/browser/install_result_code.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/navigation_simulator.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "ui/gfx/image/image_unittest_util.h"

namespace web_app {
namespace {

class WebAppInstallFromMigrateFromFieldCommandTest : public WebAppTest {
 public:
  void SetUp() override {
    WebAppTest::SetUp();

    auto* provider = FakeWebAppProvider::Get(profile());
    auto association_manager =
        std::make_unique<FakeWebAppOriginAssociationManager>(*profile());
    association_manager->set_pass_through(true);
    provider->SetOriginAssociationManager(std::move(association_manager));

    test::AwaitStartWebAppProviderAndSubsystems(profile());
  }

  WebAppRegistrar& registrar() { return provider().registrar_unsafe(); }
  WebAppCommandManager& command_manager() {
    return provider().command_manager();
  }
};

TEST_F(WebAppInstallFromMigrateFromFieldCommandTest, NoSourceAppInstalled) {
  GURL target_url("https://app.com/target");
  blink::Manifest::MigrateFrom migrate_from;
  migrate_from.id = GURL("https://app.com/source");

  blink::Manifest manifest =
      blink::Manifest::Builder(target_url, target_url, target_url)
          .SetManifestUrl(target_url)
          .SetMigrateFrom({std::move(migrate_from)})
          .BuildChecked();

  webapps::AppId target_app_id = GenerateAppIdFromManifest(manifest);

  base::test::TestFuture<WebAppInstallFromMigrateFromFieldResult> future;
  provider().scheduler().ScheduleWebAppInstallFromMigrateFromField(
      web_contents()->GetWeakPtr(), std::move(manifest), future.GetCallback());

  EXPECT_EQ(future.Get(),
            WebAppInstallFromMigrateFromFieldResult::kNoSourceAppInstalled);
  EXPECT_FALSE(registrar().GetAppById(target_app_id));
}

TEST_F(WebAppInstallFromMigrateFromFieldCommandTest, SuccessInstalled) {
  GURL source_url("https://app.com/source");
  test::InstallDummyWebApp(profile(), "Source App", source_url);

  GURL target_url("https://app.com/target");
  blink::Manifest::MigrateFrom migrate_from;
  migrate_from.id = source_url;

  blink::Manifest manifest =
      blink::Manifest::Builder(target_url, target_url, target_url)
          .SetManifestUrl(target_url)
          .SetName(u"Target App")
          .SetMigrateFrom({std::move(migrate_from)})
          .BuildChecked();

  webapps::AppId target_app_id = GenerateAppIdFromManifest(manifest);

  base::test::TestFuture<WebAppInstallFromMigrateFromFieldResult> future;
  provider().scheduler().ScheduleWebAppInstallFromMigrateFromField(
      web_contents()->GetWeakPtr(), std::move(manifest), future.GetCallback());

  EXPECT_EQ(future.Get(),
            WebAppInstallFromMigrateFromFieldResult::kSuccessInstalled);
  const WebApp* target_app = registrar().GetAppById(target_app_id);
  ASSERT_TRUE(target_app);
  EXPECT_EQ(target_app->install_state(),
            proto::InstallState::SUGGESTED_FROM_MIGRATION);
}

TEST_F(WebAppInstallFromMigrateFromFieldCommandTest,
       PreStartPrimaryPageChangedAbortsBeforeJobRuns) {
  base::HistogramTester histogram_tester;
  const GURL kInitialPageUrl("https://app.com/source_page");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kInitialPageUrl);

  GURL source_url("https://app.com/source");
  test::InstallDummyWebApp(profile(), "Source App", source_url);

  GURL target_url("https://app.com/target");
  GURL target_icon_url("https://app.com/target/icon.png");
  blink::Manifest::ImageResource icon;
  icon.src = target_icon_url;
  icon.sizes = {{144, 144}};
  icon.purpose = {blink::mojom::ManifestImageResource_Purpose::ANY};

  blink::Manifest::MigrateFrom migrate_from;
  migrate_from.id = source_url;

  blink::Manifest manifest =
      blink::Manifest::Builder(target_url, target_url, target_url)
          .SetManifestUrl(target_url)
          .SetName(u"Target App")
          .SetIcons({icon})
          .SetMigrateFrom({std::move(migrate_from)})
          .BuildChecked();

  webapps::AppId target_app_id = GenerateAppIdFromManifest(manifest);

  bool icon_fetched = false;
  auto& icon_state =
      fake_web_contents_manager().GetOrCreateIconState(target_icon_url);
  icon_state.bitmaps = {gfx::test::CreateBitmap(144, SK_ColorRED)};
  icon_state.on_icon_fetched =
      base::BindLambdaForTesting([&]() { icon_fetched = true; });

  // Hold the target AppLock so the scheduled command stays queued before start.
  auto app_lock = std::make_unique<AppLock>();
  base::test::TestFuture<void> lock_acquired;
  command_manager().lock_manager().AcquireLock(
      AppLockDescription(target_app_id), *app_lock, lock_acquired.GetCallback(),
      FROM_HERE);
  ASSERT_TRUE(lock_acquired.Wait());

  base::test::TestFuture<WebAppInstallFromMigrateFromFieldResult> future;
  provider().scheduler().ScheduleWebAppInstallFromMigrateFromField(
      web_contents()->GetWeakPtr(), std::move(manifest), future.GetCallback());

  base::test::TestFuture<void> flush_future;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_future.GetCallback());
  ASSERT_TRUE(flush_future.Wait());
  EXPECT_TRUE(
      command_manager().lock_manager().HasQueuedAppLockRequestForTesting(
          target_app_id));
  EXPECT_EQ(command_manager().GetStartedCommandCountForTesting(), 0);
  EXPECT_FALSE(future.IsReady());

  // Navigate away and back to the original URL before the command starts; the
  // new navigation creates a distinct Page, so `initiating_page_` is no longer
  // primary and StartWithLock aborts cleanly.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://other.example/landing.html"));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kInitialPageUrl);
  EXPECT_FALSE(future.IsReady());

  app_lock.reset();

  EXPECT_EQ(future.Get(),
            WebAppInstallFromMigrateFromFieldResult::kUserNavigated);
  EXPECT_FALSE(icon_fetched);
  EXPECT_FALSE(registrar().GetAppById(target_app_id));
  histogram_tester.ExpectUniqueSample(
      "WebApp.InstallFromMigrateFromField.Result",
      WebAppInstallFromMigrateFromFieldResult::kUserNavigated, 1);
}

TEST_F(WebAppInstallFromMigrateFromFieldCommandTest,
       PrimaryPageChangedDuringMigrationTargetInstallJob) {
  base::HistogramTester histogram_tester;
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://app.com/source_page"));

  GURL source_url("https://app.com/source");
  test::InstallDummyWebApp(profile(), "Source App", source_url);

  GURL target_url("https://app.com/target");
  GURL target_icon_url("https://app.com/target/icon.png");
  blink::Manifest::ImageResource icon;
  icon.src = target_icon_url;
  icon.sizes = {{144, 144}};
  icon.purpose = {blink::mojom::ManifestImageResource_Purpose::ANY};

  blink::Manifest::MigrateFrom migrate_from;
  migrate_from.id = source_url;

  blink::Manifest manifest =
      blink::Manifest::Builder(target_url, target_url, target_url)
          .SetManifestUrl(target_url)
          .SetName(u"Target App")
          .SetIcons({icon})
          .SetMigrateFrom({std::move(migrate_from)})
          .BuildChecked();

  webapps::AppId target_app_id = GenerateAppIdFromManifest(manifest);

  base::test::TestFuture<WebAppInstallFromMigrateFromFieldResult> future;
  bool icon_fetched = false;
  auto& icon_state =
      fake_web_contents_manager().GetOrCreateIconState(target_icon_url);
  icon_state.bitmaps = {gfx::test::CreateBitmap(144, SK_ColorRED)};
  icon_state.on_icon_fetched = base::BindLambdaForTesting([&]() {
    icon_fetched = true;
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("https://other.example/landing.html"));
    // Because WebAppInstallFromMigrateFromFieldCommand delegates page tracking
    // to MigrationTargetInstallJob instead of observing WebContents directly,
    // this navigation does not complete the command synchronously.
    EXPECT_FALSE(future.IsReady());
  });

  provider().scheduler().ScheduleWebAppInstallFromMigrateFromField(
      web_contents()->GetWeakPtr(), std::move(manifest), future.GetCallback());

  EXPECT_EQ(future.Get(),
            WebAppInstallFromMigrateFromFieldResult::kUserNavigated);
  EXPECT_TRUE(icon_fetched);
  EXPECT_FALSE(registrar().GetAppById(target_app_id));
  histogram_tester.ExpectUniqueSample(
      "WebApp.InstallFromMigrateFromField.Result",
      WebAppInstallFromMigrateFromFieldResult::kUserNavigated, 1);
}

TEST_F(WebAppInstallFromMigrateFromFieldCommandTest,
       WebContentsDestroyedDuringMigrationTargetInstallJob) {
  base::HistogramTester histogram_tester;
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://app.com/source_page"));

  GURL source_url("https://app.com/source");
  test::InstallDummyWebApp(profile(), "Source App", source_url);

  GURL target_url("https://app.com/target");
  GURL target_icon_url("https://app.com/target/icon.png");
  blink::Manifest::ImageResource icon;
  icon.src = target_icon_url;
  icon.sizes = {{144, 144}};
  icon.purpose = {blink::mojom::ManifestImageResource_Purpose::ANY};

  blink::Manifest::MigrateFrom migrate_from;
  migrate_from.id = source_url;

  blink::Manifest manifest =
      blink::Manifest::Builder(target_url, target_url, target_url)
          .SetManifestUrl(target_url)
          .SetName(u"Target App")
          .SetIcons({icon})
          .SetMigrateFrom({std::move(migrate_from)})
          .BuildChecked();

  webapps::AppId target_app_id = GenerateAppIdFromManifest(manifest);

  base::test::TestFuture<WebAppInstallFromMigrateFromFieldResult> future;
  bool icon_fetched = false;
  auto& icon_state =
      fake_web_contents_manager().GetOrCreateIconState(target_icon_url);
  icon_state.bitmaps = {gfx::test::CreateBitmap(144, SK_ColorRED)};
  icon_state.on_icon_fetched = base::BindLambdaForTesting([&]() {
    icon_fetched = true;
    DeleteContents();
    // Because WebAppInstallFromMigrateFromFieldCommand delegates lifetime
    // tracking to MigrationTargetInstallJob instead of observing WebContents
    // directly, deleting the WebContents does not complete the command
    // synchronously.
    EXPECT_FALSE(future.IsReady());
  });

  provider().scheduler().ScheduleWebAppInstallFromMigrateFromField(
      web_contents()->GetWeakPtr(), std::move(manifest), future.GetCallback());

  EXPECT_EQ(future.Get(),
            WebAppInstallFromMigrateFromFieldResult::kWebContentsWasDestroyed);
  EXPECT_TRUE(icon_fetched);
  EXPECT_FALSE(registrar().GetAppById(target_app_id));
  histogram_tester.ExpectUniqueSample(
      "WebApp.InstallFromMigrateFromField.Result",
      WebAppInstallFromMigrateFromFieldResult::kWebContentsWasDestroyed, 1);
}

TEST_F(WebAppInstallFromMigrateFromFieldCommandTest,
       ScheduledSynchronouslyInsidePrimaryPageChangedDoesNotAbort) {
  GURL source_url("https://app.com/source");
  test::InstallDummyWebApp(profile(), "Source App", source_url);

  GURL target_url("https://app.com/target");
  blink::Manifest::MigrateFrom migrate_from;
  migrate_from.id = source_url;

  blink::Manifest manifest =
      blink::Manifest::Builder(target_url, target_url, target_url)
          .SetManifestUrl(target_url)
          .SetName(u"Target App")
          .SetMigrateFrom({std::move(migrate_from)})
          .BuildChecked();

  webapps::AppId target_app_id = GenerateAppIdFromManifest(manifest);
  base::test::TestFuture<WebAppInstallFromMigrateFromFieldResult> future;

  class SynchronousSchedulerObserver : public content::WebContentsObserver {
   public:
    SynchronousSchedulerObserver(content::WebContents* web_contents,
                                 base::OnceClosure on_primary_page_changed)
        : content::WebContentsObserver(web_contents),
          on_primary_page_changed_(std::move(on_primary_page_changed)) {}

    void PrimaryPageChanged(content::Page& page) override {
      Observe(nullptr);
      std::move(on_primary_page_changed_).Run();
    }

   private:
    base::OnceClosure on_primary_page_changed_;
  };

  SynchronousSchedulerObserver observer(
      web_contents(), base::BindLambdaForTesting([&]() {
        provider().scheduler().ScheduleWebAppInstallFromMigrateFromField(
            web_contents()->GetWeakPtr(), std::move(manifest),
            future.GetCallback());
      }));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://app.com/source_page"));

  EXPECT_EQ(future.Get(),
            WebAppInstallFromMigrateFromFieldResult::kSuccessInstalled);
  EXPECT_TRUE(registrar().GetAppById(target_app_id));
}

// Note: More extensive testing of the installation logic (including updates)
// is covered by MigrationTargetInstallJobTest in
// c/b/web_applications/jobs/migration_target_install_job_unittest.cc.

}  // namespace
}  // namespace web_app

#endif  // CHROME_BROWSER_WEB_APPLICATIONS_COMMANDS_WEB_APP_INSTALL_FROM_MIGRATE_FROM_FIELD_COMMAND_UNITTEST_CC_

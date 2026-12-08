// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/check_deref.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/to_string.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_remover_constants.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_remover_delegate.h"
#include "chrome/browser/content_settings/cookie_settings_factory.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/web_applications/test/isolated_web_app_test_utils.h"
#include "chrome/browser/ui/web_applications/web_app_browsertest_base.h"
#include "chrome/browser/web_applications/commands/web_app_uninstall_command.h"
#include "chrome/browser/web_applications/isolated_web_apps/install/isolated_web_app_install_source.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_url_info.h"
#include "chrome/browser/web_applications/isolated_web_apps/iwa_command_scheduler.h"
#include "chrome/browser/web_applications/isolated_web_apps/remove_isolated_web_app_data.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/fake_iwa_runtime_data_provider_mixin.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/isolated_web_app_builder.h"
#include "chrome/browser/web_applications/jobs/uninstall/remove_web_app_job.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registry_update.h"
#include "chrome/browser/web_applications/web_app_sync_bridge.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/browsing_data/core/browsing_data_utils.h"
#include "components/browsing_data/core/pref_names.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/services/storage/public/mojom/local_storage_control.mojom.h"
#include "components/webapps/common/web_app_id.h"
#include "components/webapps/isolated_web_apps/test_support/signing_keys.h"
#include "content/public/browser/browsing_data_filter_builder.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/service_worker_context.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_message_handler.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/guest_view/web_view/web_view_guest.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/cookies/canonical_cookie.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/test/test_network_context.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "url/gurl.h"
#include "url/origin.h"

using ::testing::Eq;

namespace web_app {
namespace {

struct TestCookie {
  base::Time time;
  std::string data;
};

}  // namespace

// Evaluates to true if the test value is within 5% of the given value.
MATCHER_P(IsApproximately, approximate_value, "") {
  return arg > (approximate_value * 0.95) && arg < (approximate_value * 1.05);
}

class IsolatedWebAppBrowsingDataTest : public IsolatedWebAppBrowserTestHarness {
 protected:
  IsolatedWebAppUrlInfo InstallIsolatedWebApp() {
    std::unique_ptr<web_app::ScopedBundledIsolatedWebApp> app =
        web_app::IsolatedWebAppBuilder(
            web_app::ManifestBuilder().AddPermissionsPolicyWildcard(
                network::mojom::PermissionsPolicyFeature::kControlledFrame))
            .BuildBundle();
    app->TrustSigningKey();
    return app->InstallChecked(profile());
  }

  IsolatedWebAppUrlInfo ForceInstallIsolatedWebApp() {
    std::unique_ptr<web_app::ScopedBundledIsolatedWebApp> app =
        web_app::IsolatedWebAppBuilder(
            web_app::ManifestBuilder().AddPermissionsPolicyWildcard(
                network::mojom::PermissionsPolicyFeature::kControlledFrame))
            .BuildBundle();
    app->TrustSigningKey();
    return app
        ->InstallWithSource(
            profile(),
            &web_app::IsolatedWebAppInstallSource::FromExternalPolicy)
        .value();
  }

  WebAppProvider& web_app_provider() {
    return CHECK_DEREF(WebAppProvider::GetForTest(profile()));
  }

  int64_t GetIwaUsage(const IsolatedWebAppUrlInfo& url_info) {
    base::test::TestFuture<base::flat_map<url::Origin, uint64_t>> future;
    IwaCommandScheduler::From(web_app_provider())
        .GetIsolatedWebAppBrowsingData(future.GetCallback());
    base::flat_map<url::Origin, uint64_t> result = future.Get();
    return result.contains(url_info.origin()) ? result.at(url_info.origin())
                                              : 0;
  }

  void AddLocalStorageIfMissing(const content::ToRenderFrameHost& target) {
    EXPECT_TRUE(
        ExecJs(target, "localStorage.setItem('test', '!'.repeat(1000))"));
  }
  void AddLocalStorageIfMissing(extensions::WebViewGuest* guest) {
    AddLocalStorageIfMissing(guest->GetGuestMainFrame());
  }

  void SetLocalStorageValue(const content::ToRenderFrameHost& target,
                            std::string_view key,
                            std::string_view value) {
    EXPECT_TRUE(
        ExecJs(target,
               content::JsReplace("localStorage.setItem($1, $2)", key, value)));
  }

  std::string GetLocalStorageValue(const content::ToRenderFrameHost& target,
                                   std::string_view key) {
    return EvalJs(target, content::JsReplace("localStorage.getItem($1)", key))
        .ExtractString();
  }

  int GetLocalStorageCount(const content::ToRenderFrameHost& target) {
    return EvalJs(target, "localStorage.length").ExtractInt();
  }

  [[nodiscard]] bool CreateControlledFrame(content::WebContents* web_contents,
                                           const GURL& src,
                                           const std::string& partition) {
    static constexpr char kCreateControlledFrame[] = R"(
      (async function() {
        const controlledframe = document.createElement('controlledframe');
        controlledframe.setAttribute('src', $1);
        controlledframe.setAttribute('partition', $2);
        await new Promise((resolve, reject) => {
          controlledframe.addEventListener('loadcommit', resolve);
          controlledframe.addEventListener('loadabort', reject);
          document.body.appendChild(controlledframe);
        });
      })();
    )";
    return ExecJs(web_contents,
                  content::JsReplace(kCreateControlledFrame, src, partition));
  }

  std::vector<extensions::WebViewGuest*> GetWebViewGuests(
      content::WebContents* embedder_web_contents) {
    std::vector<extensions::WebViewGuest*> web_view_guests;
    embedder_web_contents->GetPrimaryMainFrame()
        ->ForEachRenderFrameHostWithAction(
            [&web_view_guests](content::RenderFrameHost* rfh) {
              if (auto* web_view =
                      extensions::WebViewGuest::FromRenderFrameHost(rfh)) {
                web_view_guests.push_back(web_view);
                return content::RenderFrameHost::FrameIterationAction::
                    kSkipChildren;
              }
              return content::RenderFrameHost::FrameIterationAction::kContinue;
            });
    return web_view_guests;
  }

  // Waits until onload has run in every Controlled Frame embedded in
  // `embedder_web_contents`. `CreateControlledFrame()` only waits for
  // `loadcommit`, at which point the response body (and its HTTP cache entry)
  // may still be in flight. The HTTP cache writes each chunk of the body
  // before handing it to the renderer, so once onload has run, the cache
  // entries for these loads are fully written.
  [[nodiscard]] bool WaitForControlledFramesToFinishLoading(
      content::WebContents* embedder_web_contents) {
    return base::test::RunUntil([&]() {
      for (extensions::WebViewGuest* guest :
           GetWebViewGuests(embedder_web_contents)) {
        if (!guest->GetGuestMainFrame()
                 ->IsDocumentOnLoadCompletedInMainFrame()) {
          return false;
        }
      }
      return true;
    });
  }

  FakeIwaRuntimeDataProviderMixin data_provider_{&mixin_host_};

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      blink::features::kControlledFrame};
};

IN_PROC_BROWSER_TEST_F(IsolatedWebAppBrowsingDataTest,
                       ControlledFrameUsageIsCounted) {
  IsolatedWebAppUrlInfo url_info = InstallIsolatedWebApp();
  BrowserWindowInterface* browser =
      LaunchWebAppBrowserAndWait(url_info.app_id());
  content::WebContents* web_contents =
      browser->tab_strip_model()->GetActiveWebContents();

  EXPECT_THAT(GetIwaUsage(url_info), Eq(0));

  // Add some usage to the IWA and make sure it's counted.
  AddLocalStorageIfMissing(web_contents);
  EXPECT_THAT(GetIwaUsage(url_info), IsApproximately(1000));

  // Create a persisted <controlledframe>, add some usage to it.
  ASSERT_TRUE(CreateControlledFrame(
      web_contents,
      embedded_https_test_server().GetURL(
          "/web_apps/simple_isolated_app/empty_title.html"),
      "persist:partition_name"));
  std::vector<extensions::WebViewGuest*> guests =
      GetWebViewGuests(web_contents);
  ASSERT_EQ(1UL, guests.size());
  AddLocalStorageIfMissing(guests[0]);
  EXPECT_THAT(GetIwaUsage(url_info), IsApproximately(2000));

  // Create another persisted <controlledframe> with a different partition name.
  ASSERT_TRUE(CreateControlledFrame(
      web_contents,
      embedded_https_test_server().GetURL(
          "/web_apps/simple_isolated_app/empty_title.html"),
      "persist:partition_name_2"));
  guests = GetWebViewGuests(web_contents);
  ASSERT_EQ(2UL, guests.size());
  AddLocalStorageIfMissing(guests[0]);
  AddLocalStorageIfMissing(guests[1]);
  EXPECT_THAT(GetIwaUsage(url_info), IsApproximately(3000));

  // Create an in-memory <controlledframe> that won't count towards IWA usage.
  ASSERT_TRUE(CreateControlledFrame(
      web_contents,
      embedded_https_test_server().GetURL(
          "/web_apps/simple_isolated_app/empty_title.html"),
      "unpersisted"));
  guests = GetWebViewGuests(web_contents);
  ASSERT_EQ(3UL, guests.size());
  AddLocalStorageIfMissing(guests[0]);
  AddLocalStorageIfMissing(guests[1]);
  AddLocalStorageIfMissing(guests[2]);
  EXPECT_THAT(GetIwaUsage(url_info), IsApproximately(3000));
}

// Regression test for b/581298429: when a K2-signed bundle is force-installed
// atop a user-installed app whose signing key K1 was revoked by a key rotation,
// service workers registered by the K1 version must be removed, while other
// user data is kept.
IN_PROC_BROWSER_TEST_F(IsolatedWebAppBrowsingDataTest,
                       PolicyInstallAtopRevokedKeyRemovesServiceWorkers) {
  const web_package::test::EcdsaP256KeyPair k2 =
      test::GetDefaultEcdsaP256KeyPair();
  std::unique_ptr<ScopedBundledIsolatedWebApp> user_app =
      IsolatedWebAppBuilder(ManifestBuilder().SetVersion("1.0.0"))
          .AddJs("/sw.js", "self.addEventListener('fetch', () => {});")
          .BuildBundle(test::GetDefaultEd25519KeyPair());
  user_app->TrustSigningKey();
  const IsolatedWebAppUrlInfo url_info = user_app->InstallChecked(profile());
  content::ServiceWorkerContext* sw_context =
      profile()
          ->GetStoragePartition(url_info.storage_partition_config(profile()))
          ->GetServiceWorkerContext();
  auto has_service_worker = [&] {
    base::test::TestFuture<content::ServiceWorkerCapability> future;
    sw_context->CheckHasServiceWorker(
        url_info.origin().GetURL(),
        blink::StorageKey::CreateFirstParty(url_info.origin()),
        future.GetCallback());
    return future.Get() != content::ServiceWorkerCapability::NO_SERVICE_WORKER;
  };

  content::WebContents* web_contents =
      LaunchWebAppBrowserAndWait(url_info.app_id())
          ->tab_strip_model()
          ->GetActiveWebContents();
  ASSERT_TRUE(ExecJs(web_contents, R"(
    (async () => {
      const policy = trustedTypes.createPolicy('sw', {
        createScriptURL: (url) => url,
      });
      await navigator.serviceWorker.register(policy.createScriptURL('/sw.js'));
      await navigator.serviceWorker.ready;
    })();
  )"));
  SetLocalStorageValue(web_contents, "key", "value");
  ASSERT_TRUE(has_service_worker());

  // Hard-rotate K1 to K2 and force-install a newer K2-signed version atop.
  data_provider_->Update([&](auto& update) {
    update.AddToManagedAllowlist(url_info.web_bundle_id())
        .AddToKeyRotations(url_info.web_bundle_id(), k2.public_key.bytes());
  });
  std::unique_ptr<ScopedBundledIsolatedWebApp> policy_app =
      IsolatedWebAppBuilder(ManifestBuilder().SetVersion("2.0.0"))
          .BuildBundle(url_info.web_bundle_id(), {k2});
  policy_app->TrustSigningKey();
  ASSERT_TRUE(
      policy_app
          ->InstallWithSource(profile(),
                              &IsolatedWebAppInstallSource::FromExternalPolicy)
          .has_value());

  EXPECT_FALSE(has_service_worker());
  EXPECT_EQ(GetLocalStorageValue(LaunchWebAppBrowserAndWait(url_info.app_id())
                                     ->tab_strip_model()
                                     ->GetActiveWebContents(),
                                 "key"),
            "value");
}

class IsolatedWebAppBrowsingDataClearingTest
    : public IsolatedWebAppBrowsingDataTest {
 protected:
  void ClearData(const IsolatedWebAppUrlInfo& url_info) {
    base::RunLoop run_loop;
    auto* browsing_data_remover = profile()->GetBrowsingDataRemover();
    browsing_data_remover->SetWouldCompleteCallbackForTesting(
        base::BindLambdaForTesting([&](base::OnceClosure callback) {
          if (browsing_data_remover->GetPendingTaskCountForTesting() == 1) {
            run_loop.Quit();
          }
          std::move(callback).Run();
        }));

    web_app::RemoveIsolatedWebAppBrowsingData(profile(), url_info.origin(),
                                              base::DoNothing());
    run_loop.Run();

    browsing_data_remover->SetWouldCompleteCallbackForTesting(
        base::NullCallback());
  }

  void ClearTimeRangedData(browsing_data::TimePeriod time_period) {
    base::RunLoop run_loop;
    auto* browsing_data_remover = profile()->GetBrowsingDataRemover();
    browsing_data_remover->SetWouldCompleteCallbackForTesting(
        base::BindLambdaForTesting([&](base::OnceClosure callback) {
          if (browsing_data_remover->GetPendingTaskCountForTesting() == 1) {
            run_loop.Quit();
          }
          std::move(callback).Run();
        }));
    // Navigating to chrome://settings/clearBrowserData here is an
    // overkill, as the sheer amount of time needed for navigation there and
    // waiting for load causes test instability - also, testing the
    // functionality of WebUI here is not the point. The following however
    // should emulate exactly what happens when all three checkboxes in the
    // basic tab there are checked (history, cache and cookies).
    browsing_data_remover->Remove(
        browsing_data::CalculateBeginDeleteTime(time_period),
        browsing_data::CalculateEndDeleteTime(time_period),
        /*remove_mask=*/
        // Basic checkbox: prefs::kDeleteBrowsingHistoryBasic ->
        // BrowsingDataType::HISTORY ->
        // chrome_browsing_data_remover::DATA_TYPE_HISTORY
        chrome_browsing_data_remover::DATA_TYPE_HISTORY |
            // Basic checkbox: prefs::kDeleteCacheBasic ->
            // BrowsingDataType::CACHE -> BrowsingDataRemover::DATA_TYPE_CACHE
            content::BrowsingDataRemover::DATA_TYPE_CACHE |
            // Basic checkbox: prefs::kDeleteCookiesBasic ->
            // browsing_data::BrowsingDataType::SITE_DATA ->
            // chrome_browsing_data_remover::DATA_TYPE_SITE_DATA
            chrome_browsing_data_remover::DATA_TYPE_SITE_DATA,
        content::BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB);
    run_loop.Run();
    browsing_data_remover->SetWouldCompleteCallbackForTesting(
        base::NullCallback());
  }

  void ClearAllTimeData() {
    ClearTimeRangedData(browsing_data::TimePeriod::ALL_TIME);
  }

  void Uninstall(const IsolatedWebAppUrlInfo& url_info) {
    base::RunLoop run_loop;
    auto* browsing_data_remover = profile()->GetBrowsingDataRemover();
    browsing_data_remover->SetWouldCompleteCallbackForTesting(
        base::BindLambdaForTesting([&](base::OnceClosure callback) {
          if (browsing_data_remover->GetPendingTaskCountForTesting() == 1) {
            run_loop.Quit();
          }
          std::move(callback).Run();
        }));

    base::test::TestFuture<webapps::UninstallResultCode> future;
    provider().scheduler().RemoveUserUninstallableManagements(
        url_info.app_id(), webapps::WebappUninstallSource::kAppsPage,
        future.GetCallback());

    auto code = future.Get();
    ASSERT_TRUE(code == webapps::UninstallResultCode::kAppRemoved);
    run_loop.Run();
  }

  void ForceUninstall(const IsolatedWebAppUrlInfo& url_info) {
    base::RunLoop run_loop;
    auto* browsing_data_remover = profile()->GetBrowsingDataRemover();
    browsing_data_remover->SetWouldCompleteCallbackForTesting(
        base::BindLambdaForTesting([&](base::OnceClosure callback) {
          if (browsing_data_remover->GetPendingTaskCountForTesting() == 1) {
            run_loop.Quit();
          }
          std::move(callback).Run();
        }));

    base::test::TestFuture<webapps::UninstallResultCode> future;
    provider().scheduler().RemoveInstallManagementMaybeUninstall(
        url_info.app_id(), WebAppManagement::Type::kIwaPolicy,
        webapps::WebappUninstallSource::kIwaEnterprisePolicy,
        future.GetCallback());
    auto code = future.Get();
    ASSERT_TRUE(code == webapps::UninstallResultCode::kAppRemoved);
    run_loop.Run();
  }

  int64_t GetCacheSize(content::StoragePartition* storage_partition) {
    base::test::TestFuture<bool, int64_t> future;

    storage_partition->GetNetworkContext()->ComputeHttpCacheSize(
        base::Time::Min(), base::Time::Max(),
        mojo::WrapCallbackWithDefaultInvokeIfNotRun(
            future.GetCallback(),
            /* is_upper_limit = */ false,
            /* result_or_error = */ -1));

    std::tuple<bool, int64_t> result = future.Get();

    int64_t cache_size_or_error = std::get<1>(result);
    CHECK(cache_size_or_error >= 0);
    return cache_size_or_error;
  }

  bool SetCookie(
      content::StoragePartition* storage_partition,
      const GURL& url,
      const base::Time time,
      const std::string& cookie_line,
      const std::optional<net::CookiePartitionKey>& cookie_partition_key) {
    mojo::Remote<network::mojom::CookieManager> cookie_manager;
    storage_partition->GetNetworkContext()->GetCookieManager(
        cookie_manager.BindNewPipeAndPassReceiver());

    auto cookie_obj = net::CanonicalCookie::CreateForTesting(
        url, cookie_line, time, net::CookieSourceType::kOther,
        /*server_time=*/std::nullopt, cookie_partition_key);

    base::test::TestFuture<net::CookieAccessResult> future;
    cookie_manager->SetCanonicalCookie(*cookie_obj, url,
                                       net::CookieOptions::MakeAllInclusive(),
                                       future.GetCallback());
    return future.Take().status.IsInclude();
  }

  net::CookieList GetAllCookies(content::StoragePartition* storage_partition) {
    mojo::Remote<network::mojom::CookieManager> cookie_manager;
    storage_partition->GetNetworkContext()->GetCookieManager(
        cookie_manager.BindNewPipeAndPassReceiver());
    base::test::TestFuture<const net::CookieList&> future;
    cookie_manager->GetAllCookies(future.GetCallback());
    return future.Take();
  }
};

IN_PROC_BROWSER_TEST_F(IsolatedWebAppBrowsingDataClearingTest,
                       LocalStorageCleared) {
  // Install 2 IWAs and add data to each.
  IsolatedWebAppUrlInfo url_info1 = InstallIsolatedWebApp();
  BrowserWindowInterface* browser1 =
      LaunchWebAppBrowserAndWait(url_info1.app_id());
  content::WebContents* web_contents1 =
      browser1->tab_strip_model()->GetActiveWebContents();

  EXPECT_THAT(GetIwaUsage(url_info1), Eq(0));
  AddLocalStorageIfMissing(web_contents1);
  EXPECT_THAT(GetIwaUsage(url_info1), IsApproximately(1000));

  IsolatedWebAppUrlInfo url_info2 = InstallIsolatedWebApp();
  BrowserWindowInterface* browser2 =
      LaunchWebAppBrowserAndWait(url_info2.app_id());
  content::WebContents* web_contents2 =
      browser2->tab_strip_model()->GetActiveWebContents();

  EXPECT_THAT(GetIwaUsage(url_info2), Eq(0));
  AddLocalStorageIfMissing(web_contents2);
  EXPECT_THAT(GetIwaUsage(url_info2), IsApproximately(1000));

  ASSERT_TRUE(CreateControlledFrame(
      web_contents2,
      embedded_https_test_server().GetURL(
          "/web_apps/simple_isolated_app/empty_title.html"),
      "persist:partition_name"));
  std::vector<extensions::WebViewGuest*> guests =
      GetWebViewGuests(web_contents2);
  ASSERT_EQ(1UL, guests.size());
  AddLocalStorageIfMissing(guests[0]);
  EXPECT_THAT(GetIwaUsage(url_info2), IsApproximately(2000));

  ClearData(url_info2);

  EXPECT_THAT(GetIwaUsage(url_info1), IsApproximately(1000));
  EXPECT_THAT(GetIwaUsage(url_info2), Eq(0));
}

IN_PROC_BROWSER_TEST_F(IsolatedWebAppBrowsingDataClearingTest, CacheCleared) {
  auto cache_test_server = std::make_unique<net::EmbeddedTestServer>();
  cache_test_server->AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("content/test/data")));
  ASSERT_TRUE(cache_test_server->Start());

  IsolatedWebAppUrlInfo url_info = InstallIsolatedWebApp();
  BrowserWindowInterface* browser =
      LaunchWebAppBrowserAndWait(url_info.app_id());
  content::WebContents* web_contents =
      browser->tab_strip_model()->GetActiveWebContents();

  // Load a cached resource in an iframe to put something in the IWA main
  // StoragePartition cache.
  GURL cache_url = embedded_https_test_server().GetURL(
      "/set-header?"
      "Cache-Control: max-age=60&"
      "Cross-Origin-Resource-Policy: cross-origin");
  CreateIframe(web_contents->GetPrimaryMainFrame(), "child", cache_url,
               /*permissions_policy=*/"");

  // Create both a persistent and a non-persistent Controlled Frame partitions.
  ASSERT_TRUE(CreateControlledFrame(web_contents, cache_url,
                                    "persist:partition_name_0"));
  ASSERT_TRUE(
      CreateControlledFrame(web_contents, cache_url, "partition_name_1"));
  ASSERT_TRUE(WaitForControlledFramesToFinishLoading(web_contents));

  std::vector<content::StoragePartitionConfig> storage_partition_configs{
      url_info.storage_partition_config(profile()),
      url_info.GetStoragePartitionConfigForControlledFrame(
          profile(), "partition_name_0", /*in_memory=*/false),
      url_info.GetStoragePartitionConfigForControlledFrame(
          profile(), "partition_name_1", /*in_memory=*/true)};

  for (const auto& config : storage_partition_configs) {
    SCOPED_TRACE("partition_name: " + config.partition_name());
    content::StoragePartition* partition =
        profile()->GetStoragePartition(config, false);
    ASSERT_TRUE(partition);
    ASSERT_GT(GetCacheSize(partition), 0);
  }

  ClearData(url_info);

  for (const auto& config : storage_partition_configs) {
    SCOPED_TRACE("partition_name: " + config.partition_name());
    content::StoragePartition* partition =
        profile()->GetStoragePartition(config, false);
    ASSERT_TRUE(partition);
    EXPECT_EQ(GetCacheSize(partition), 0);
  }
}

IN_PROC_BROWSER_TEST_F(IsolatedWebAppBrowsingDataClearingTest, CookieCleared) {
  IsolatedWebAppUrlInfo url_info = InstallIsolatedWebApp();
  BrowserWindowInterface* browser =
      LaunchWebAppBrowserAndWait(url_info.app_id());
  content::WebContents* web_contents =
      browser->tab_strip_model()->GetActiveWebContents();

  // Create both a persistent and a non-persistent partitions.
  ASSERT_TRUE(CreateControlledFrame(
      web_contents,
      embedded_https_test_server().GetURL(
          "/web_apps/simple_isolated_app/empty_title.html"),
      "persist:partition_name_0"));
  ASSERT_TRUE(CreateControlledFrame(
      web_contents,
      embedded_https_test_server().GetURL(
          "/web_apps/simple_isolated_app/empty_title.html"),
      "partition_name_1"));

  std::vector<content::StoragePartitionConfig> storage_partition_configs{
      url_info.storage_partition_config(profile()),
      url_info.GetStoragePartitionConfigForControlledFrame(
          profile(), "partition_name_0", /*in_memory=*/false),
      url_info.GetStoragePartitionConfigForControlledFrame(
          profile(), "partition_name_1", /*in_memory=*/true)};

  // Set a partitioned and an unpartitioned cookie for each storage partition
  // and verify initial cookie state.
  for (const auto& config : storage_partition_configs) {
    SCOPED_TRACE("partition_name: " + config.partition_name());
    content::StoragePartition* partition =
        profile()->GetStoragePartition(config, false);
    ASSERT_TRUE(partition);
    // Unpartitioned Cookie
    ASSERT_TRUE(SetCookie(partition, GURL("http://a.com"), base::Time::Now(),
                          "A=0", std::nullopt));
    // Partitioned Cookie
    ASSERT_TRUE(SetCookie(
        partition, GURL("https://c.com"), base::Time::Now(),
        "A=0; secure; partitioned",
        net::CookiePartitionKey::FromURLForTesting(GURL("https://d.com"))));
    ASSERT_EQ(GetAllCookies(partition).size(), 2UL);
  }

  ClearData(url_info);

  for (const auto& config : storage_partition_configs) {
    SCOPED_TRACE("partition_name: " + config.partition_name());
    content::StoragePartition* partition =
        profile()->GetStoragePartition(config, false);
    ASSERT_TRUE(partition);
    EXPECT_EQ(GetAllCookies(partition).size(), 0UL);
  }
}

IN_PROC_BROWSER_TEST_F(IsolatedWebAppBrowsingDataClearingTest,
                       PopupsContentSettingClearedOnUninstall) {
  IsolatedWebAppUrlInfo url_info = ForceInstallIsolatedWebApp();
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile());

  const GURL app_scope = web_app_provider()
                             .registrar_unsafe()
                             .GetAppById(url_info.app_id())
                             ->scope();

  ContentSetting default_popup_setting =
      settings_map->GetDefaultContentSetting(ContentSettingsType::POPUPS,
                                             /*provider_id=*/nullptr);

  EXPECT_EQ(settings_map->GetContentSetting(app_scope, GURL(),
                                            ContentSettingsType::POPUPS),
            CONTENT_SETTING_ALLOW);

  ForceUninstall(url_info);

  EXPECT_EQ(settings_map->GetContentSetting(app_scope, GURL(),
                                            ContentSettingsType::POPUPS),
            default_popup_setting);
}

IN_PROC_BROWSER_TEST_F(IsolatedWebAppBrowsingDataClearingTest,
                       DataClearedOnUninstall) {
  IsolatedWebAppUrlInfo url_info = InstallIsolatedWebApp();
  BrowserWindowInterface* browser =
      LaunchWebAppBrowserAndWait(url_info.app_id());
  content::WebContents* web_contents =
      browser->tab_strip_model()->GetActiveWebContents();

  // Create both a persistent and a non-persistent partitions.
  ASSERT_TRUE(CreateControlledFrame(
      web_contents,
      embedded_https_test_server().GetURL(
          "/web_apps/simple_isolated_app/empty_title.html"),
      "persist:partition_name_0"));
  ASSERT_TRUE(CreateControlledFrame(
      web_contents,
      embedded_https_test_server().GetURL(
          "/web_apps/simple_isolated_app/empty_title.html"),
      "partition_name_1"));

  std::vector<content::StoragePartitionConfig> storage_partition_configs{
      url_info.storage_partition_config(profile()),
      url_info.GetStoragePartitionConfigForControlledFrame(
          profile(), "partition_name_0", /*in_memory=*/false),
      url_info.GetStoragePartitionConfigForControlledFrame(
          profile(), "partition_name_1", /*in_memory=*/true)};

  // Set a partitioned and an unpartitioned cookie for each storage partition
  // and verify initial cookie state.
  for (const auto& config : storage_partition_configs) {
    SCOPED_TRACE("partition_name: " + config.partition_name());
    content::StoragePartition* partition =
        profile()->GetStoragePartition(config, false);
    ASSERT_TRUE(partition);
    // Unpartitioned Cookie
    ASSERT_TRUE(SetCookie(partition, GURL("http://a.com"), base::Time::Now(),
                          "A=0", std::nullopt));
    // Partitioned Cookie
    ASSERT_TRUE(SetCookie(
        partition, GURL("https://c.com"), base::Time::Now(),
        "A=0; secure; partitioned",
        net::CookiePartitionKey::FromURLForTesting(GURL("https://d.com"))));
    ASSERT_EQ(GetAllCookies(partition).size(), 2UL);
  }

  Uninstall(url_info);

  for (const auto& config : storage_partition_configs) {
    SCOPED_TRACE("partition_name: " + config.partition_name());
    content::StoragePartition* partition =
        profile()->GetStoragePartition(config, false);
    ASSERT_TRUE(partition);
    EXPECT_EQ(GetAllCookies(partition).size(), 0UL);
  }
}

IN_PROC_BROWSER_TEST_F(IsolatedWebAppBrowsingDataClearingTest,
                       ClearBrowserDataAllTime_InstalledIWA) {
  auto cache_test_server = std::make_unique<net::EmbeddedTestServer>();
  cache_test_server->AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("content/test/data")));
  ASSERT_TRUE(cache_test_server->Start());

  // Set up IWA.
  IsolatedWebAppUrlInfo url_info = InstallIsolatedWebApp();
  BrowserWindowInterface* browser =
      LaunchWebAppBrowserAndWait(url_info.app_id());
  content::WebContents* web_contents =
      browser->tab_strip_model()->GetActiveWebContents();
  // Create cache data in the IWA's main, persistent, and non-persistent
  // Controlled Frame StoragePartition.
  GURL cache_url = embedded_https_test_server().GetURL(
      "/set-header?"
      "Cache-Control: max-age=60&"
      "Cross-Origin-Resource-Policy: cross-origin");
  CreateIframe(web_contents->GetPrimaryMainFrame(), "child", cache_url,
               /*permissions_policy=*/"");
  ASSERT_TRUE(CreateControlledFrame(web_contents, cache_url,
                                    "persist:partition_name_0"));
  ASSERT_TRUE(
      CreateControlledFrame(web_contents, cache_url, "partition_name_1"));
  ASSERT_TRUE(WaitForControlledFramesToFinishLoading(web_contents));

  std::vector<content::StoragePartitionConfig> storage_partition_configs{
      url_info.storage_partition_config(profile()),
      url_info.GetStoragePartitionConfigForControlledFrame(
          profile(), "partition_name_0", /*in_memory=*/false),
      url_info.GetStoragePartitionConfigForControlledFrame(
          profile(), "partition_name_1", /*in_memory=*/true)};

  ASSERT_THAT(GetIwaUsage(url_info), 0);
  AddLocalStorageIfMissing(web_contents);
  ASSERT_THAT(GetIwaUsage(url_info), IsApproximately(1000));
  std::vector<extensions::WebViewGuest*> guests =
      GetWebViewGuests(web_contents);
  ASSERT_EQ(guests.size(), 2UL);
  AddLocalStorageIfMissing(guests[0]);
  AddLocalStorageIfMissing(guests[1]);
  // 2000 because non-persistent partitions are not counted toward usage.
  ASSERT_THAT(GetIwaUsage(url_info), IsApproximately(2000));

  // Set a partitioned and an unpartitioned cookie for each storage partition
  // and verify initial cookie and cache state.
  for (const auto& config : storage_partition_configs) {
    SCOPED_TRACE("partition_name: " + config.partition_name());
    content::StoragePartition* partition =
        profile()->GetStoragePartition(config, false);
    ASSERT_TRUE(partition);
    // Unpartitioned Cookie
    ASSERT_TRUE(SetCookie(partition, GURL("http://a.com"), base::Time::Now(),
                          "A=0", std::nullopt));
    // Partitioned Cookie
    ASSERT_TRUE(SetCookie(
        partition, GURL("https://c.com"), base::Time::Now(),
        "A=0; secure; partitioned",
        net::CookiePartitionKey::FromURLForTesting(GURL("https://d.com"))));
    // Each partition should have 2 cookies.
    ASSERT_EQ(GetAllCookies(partition).size(), 2UL);
    // Each partition should have cache.
    ASSERT_GT(GetCacheSize(partition), 0);
  }

  ClearAllTimeData();

  for (const auto& config : storage_partition_configs) {
    SCOPED_TRACE("partition_name: " + config.partition_name());
    content::StoragePartition* partition =
        profile()->GetStoragePartition(config, false);
    ASSERT_TRUE(partition);
    // Cookies cleared.
    EXPECT_EQ(GetAllCookies(partition).size(), 0UL);
    // Cache cleared.
    EXPECT_EQ(GetCacheSize(partition), 0);
  }
  EXPECT_THAT(GetIwaUsage(url_info), 0);
}

IN_PROC_BROWSER_TEST_F(IsolatedWebAppBrowsingDataClearingTest,
                       ClearBrowserDataAllTime_IWAUninstalling) {
  auto cache_test_server = std::make_unique<net::EmbeddedTestServer>();
  cache_test_server->AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("content/test/data")));
  ASSERT_TRUE(cache_test_server->Start());

  // Set up IWA.
  IsolatedWebAppUrlInfo url_info = InstallIsolatedWebApp();
  BrowserWindowInterface* browser2 =
      LaunchWebAppBrowserAndWait(url_info.app_id());
  content::WebContents* web_contents =
      browser2->tab_strip_model()->GetActiveWebContents();
  GURL cache_url = embedded_https_test_server().GetURL(
      "/set-header?"
      "Cache-Control: max-age=60&"
      "Cross-Origin-Resource-Policy: cross-origin");
  // Create cache data in the IWA's main, persistent, and non-persistent
  // Controlled Frame StoragePartition.
  CreateIframe(web_contents->GetPrimaryMainFrame(), "child", cache_url,
               /*permissions_policy=*/"");
  ASSERT_TRUE(CreateControlledFrame(web_contents, cache_url,
                                    "persist:partition_name_0"));
  ASSERT_TRUE(
      CreateControlledFrame(web_contents, cache_url, "partition_name_1"));
  ASSERT_TRUE(WaitForControlledFramesToFinishLoading(web_contents));
  // Put the IWA in the uninstalling stage.
  {
    ScopedRegistryUpdate update =
        web_app_provider().sync_bridge_unsafe().BeginUpdate();
    update->UpdateApp(url_info.app_id())->SetIsUninstalling(true);
  }
  ASSERT_TRUE(web_app_provider()
                  .registrar_unsafe()
                  .GetAppById(url_info.app_id())
                  ->is_uninstalling());

  std::vector<content::StoragePartitionConfig> storage_partition_configs{
      url_info.storage_partition_config(profile()),
      url_info.GetStoragePartitionConfigForControlledFrame(
          profile(), "partition_name_0", /*in_memory=*/false),
      url_info.GetStoragePartitionConfigForControlledFrame(
          profile(), "partition_name_1", /*in_memory=*/true)};

  // Set a partitioned and an unpartitioned cookie for each storage partition
  // and verify initial cookie and cache state.
  for (const auto& config : storage_partition_configs) {
    SCOPED_TRACE("partition_name: " + config.partition_name());
    content::StoragePartition* partition =
        profile()->GetStoragePartition(config, false);
    ASSERT_TRUE(partition);
    ASSERT_TRUE(SetCookie(partition, GURL("http://a.com"), base::Time::Now(),
                          "A=0", std::nullopt));
    ASSERT_TRUE(SetCookie(
        partition, GURL("https://c.com"), base::Time::Now(),
        "A=0; secure; partitioned",
        net::CookiePartitionKey::FromURLForTesting(GURL("https://d.com"))));
    ASSERT_EQ(GetAllCookies(partition).size(), 2UL);
    ASSERT_GT(GetCacheSize(partition), 0);
  }

  ClearAllTimeData();

  for (const auto& config : storage_partition_configs) {
    SCOPED_TRACE("partition_name: " + config.partition_name());
    content::StoragePartition* partition =
        profile()->GetStoragePartition(config, false);
    ASSERT_TRUE(partition);
    // Cookies cleared.
    EXPECT_EQ(GetAllCookies(partition).size(), 0UL);
    // Cache cleared.
    EXPECT_EQ(GetCacheSize(partition), 0);
  }
  EXPECT_THAT(GetIwaUsage(url_info), 0);
}

IN_PROC_BROWSER_TEST_F(IsolatedWebAppBrowsingDataClearingTest,
                       ClearBrowserDataTimeRanged) {
  auto cache_test_server = std::make_unique<net::EmbeddedTestServer>();
  cache_test_server->AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("content/test/data")));
  ASSERT_TRUE(cache_test_server->Start());

  IsolatedWebAppUrlInfo url_info1 = InstallIsolatedWebApp();
  BrowserWindowInterface* browser1 =
      LaunchWebAppBrowserAndWait(url_info1.app_id());
  content::WebContents* web_contents1 =
      browser1->tab_strip_model()->GetActiveWebContents();
  // Create both a persistent and a non-persistent partitions.
  ASSERT_TRUE(CreateControlledFrame(
      web_contents1,
      cache_test_server->GetURL("/page_with_cached_subresource.html"),
      "persist:partition_name_0"));
  ASSERT_TRUE(CreateControlledFrame(
      web_contents1,
      cache_test_server->GetURL("/page_with_cached_subresource.html"),
      "partition_name_1"));

  std::vector<content::StoragePartitionConfig> storage_partition_configs{
      url_info1.storage_partition_config(profile()),
      url_info1.GetStoragePartitionConfigForControlledFrame(
          profile(), "partition_name_0", /*in_memory=*/false),
      url_info1.GetStoragePartitionConfigForControlledFrame(
          profile(), "partition_name_1", /*in_memory=*/true)};

  // Set cookies for: 3 days ago, 10 days ago.
  const std::vector<TestCookie> cookietest_cases{
      {base::Time::Now() - base::Days(3), "b=1"},
      {base::Time::Now() - base::Days(10), "c=2"}};
  for (const auto& cookie : cookietest_cases) {
    for (const auto& config : storage_partition_configs) {
      SCOPED_TRACE("partition_name: " + config.partition_name());
      content::StoragePartition* partition =
          profile()->GetStoragePartition(config, false);
      ASSERT_TRUE(partition);
      // Set a partitioned and an unpartitioned cookie for each storage
      // partition. Unpartitioned Cookie
      ASSERT_TRUE(SetCookie(partition, GURL("http://a.com"), cookie.time,
                            cookie.data, std::nullopt));
      // Partitioned Cookie
      ASSERT_TRUE(SetCookie(
          partition, GURL("https://c.com"), cookie.time,
          cookie.data + "; secure; partitioned",
          net::CookiePartitionKey::FromURLForTesting(GURL("https://d.com"))));
    }
  }

  for (const auto& config : storage_partition_configs) {
    SCOPED_TRACE("partition_name: " + config.partition_name());
    content::StoragePartition* partition =
        profile()->GetStoragePartition(config, false);
    ASSERT_TRUE(partition);
    // Each partition should have 4 cookies.
    ASSERT_EQ(GetAllCookies(partition).size(), 4UL);
  }

  ClearTimeRangedData(browsing_data::TimePeriod::LAST_WEEK);
  for (const auto& config : storage_partition_configs) {
    SCOPED_TRACE("partition_name: " + config.partition_name());
    content::StoragePartition* partition =
        profile()->GetStoragePartition(config, false);
    ASSERT_TRUE(partition);
    // 2 cookies should be cleared, 2 left.
    EXPECT_EQ(GetAllCookies(partition).size(), 2UL);
  }

  ClearTimeRangedData(browsing_data::TimePeriod::FOUR_WEEKS);
  for (const auto& config : storage_partition_configs) {
    SCOPED_TRACE("partition_name: " + config.partition_name());
    content::StoragePartition* partition =
        profile()->GetStoragePartition(config, false);
    ASSERT_TRUE(partition);
    // All cookies should be cleared, 0 left.
    EXPECT_EQ(GetAllCookies(partition).size(), 0UL);
  }
}

IN_PROC_BROWSER_TEST_F(IsolatedWebAppBrowsingDataClearingTest,
                       CrossOriginIframeClearSiteDataHeader) {
  IsolatedWebAppUrlInfo url_info = InstallIsolatedWebApp();
  content::StoragePartition* iwa_main_storage_partition =
      profile()->GetStoragePartition(
          url_info.storage_partition_config(profile()));

  BrowserWindowInterface* browser =
      LaunchWebAppBrowserAndWait(url_info.app_id());
  content::RenderFrameHost* rfh =
      browser->tab_strip_model()->GetActiveWebContents()->GetPrimaryMainFrame();

  ASSERT_NE(embedded_https_test_server().GetOrigin(), url_info.origin());

  GURL cookie_url = embedded_https_test_server().GetURL(
      "/web_apps/simple_isolated_app/cookie.html");
  CookieSettingsFactory::GetForProfile(browser->GetProfile())
      ->SetCookieSetting(cookie_url, CONTENT_SETTING_ALLOW);
  CreateIframe(rfh, "child_0", cookie_url, "");
  auto* iframe_rfh = content::ChildFrameAt(rfh, 0);

  net::CookieList cookie_list = GetAllCookies(iwa_main_storage_partition);
  ASSERT_EQ(cookie_list.size(), 1UL);
  ASSERT_EQ(cookie_list[0].Domain(),
            embedded_https_test_server().GetOrigin().host());

  content::RenderFrameHost* cookie_iframe_rfh = content::ChildFrameAt(rfh, 0);
  SetLocalStorageValue(cookie_iframe_rfh, "foo", "bar");
  ASSERT_EQ(GetLocalStorageCount(cookie_iframe_rfh), 1);
  ASSERT_EQ(GetLocalStorageValue(cookie_iframe_rfh, "foo"), "bar");

  int64_t old_cache_size = GetCacheSize(iwa_main_storage_partition);

  GURL clear_site_data_url = embedded_https_test_server().GetURL(
      "/web_apps/simple_isolated_app/clear_site_data.html");
  ASSERT_TRUE(
      content::NavigateToURLFromRenderer(iframe_rfh, clear_site_data_url));

  // Not all cache on the StoragePartition is deleted. But it should be
  // smaller than previous value.
  EXPECT_LT(GetCacheSize(iwa_main_storage_partition), old_cache_size);
  // Verify cookie cleared.
  cookie_list = GetAllCookies(iwa_main_storage_partition);
  EXPECT_EQ(cookie_list.size(), 0UL);
  // Verify localStorage cleared.
  EXPECT_EQ(GetLocalStorageCount(content::ChildFrameAt(rfh, 0)), 0);
}

IN_PROC_BROWSER_TEST_F(IsolatedWebAppBrowsingDataClearingTest,
                       ControlledFrameClearSiteDataHeader) {
  const std::string partition_name("test_partition");
  for (const bool in_memory : {true, false}) {
    SCOPED_TRACE(base::StrCat({"Controlled Frame partition is in-memory: ",
                               base::ToString(in_memory)}));
    IsolatedWebAppUrlInfo url_info = InstallIsolatedWebApp();

    BrowserWindowInterface* browser =
        LaunchWebAppBrowserAndWait(url_info.app_id());
    content::WebContents* web_contents =
        browser->tab_strip_model()->GetActiveWebContents();

    ASSERT_NE(embedded_https_test_server().GetOrigin(), url_info.origin());

    GURL cookie_url = embedded_https_test_server().GetURL(
        "/web_apps/simple_isolated_app/cookie.html");
    ASSERT_TRUE(CreateControlledFrame(
        web_contents, cookie_url,
        base::StrCat({(in_memory ? "" : "persist:") + partition_name})));
    std::vector<extensions::WebViewGuest*> guests =
        GetWebViewGuests(web_contents);
    ASSERT_EQ(guests.size(), 1UL);

    content::StoragePartition* controlled_frame_partition =
        profile()->GetStoragePartition(
            url_info.GetStoragePartitionConfigForControlledFrame(
                profile(), partition_name, in_memory),
            /*can_create=*/false);
    ASSERT_TRUE(controlled_frame_partition);

    net::CookieList cookie_list = GetAllCookies(controlled_frame_partition);
    ASSERT_EQ(cookie_list.size(), 1UL);
    ASSERT_EQ(cookie_list[0].Domain(),
              embedded_https_test_server().GetOrigin().host());

    content::RenderFrameHost* controlled_frame_rfh =
        guests[0]->GetGuestMainFrame();
    SetLocalStorageValue(controlled_frame_rfh, "foo", "bar");
    ASSERT_EQ(GetLocalStorageCount(controlled_frame_rfh), 1);
    ASSERT_EQ(GetLocalStorageValue(controlled_frame_rfh, "foo"), "bar");

    ASSERT_TRUE(WaitForControlledFramesToFinishLoading(web_contents));
    int64_t old_cache_size = GetCacheSize(controlled_frame_partition);

    GURL clear_site_data_url = embedded_https_test_server().GetURL(
        "/web_apps/simple_isolated_app/clear_site_data.html");
    ASSERT_TRUE(content::NavigateToURLFromRenderer(controlled_frame_rfh,
                                                   clear_site_data_url));

    // Not all cache on the StoragePartition is deleted. But it should be
    // smaller than previous value.
    EXPECT_LT(GetCacheSize(controlled_frame_partition), old_cache_size);
    // Verify cookie cleared.
    cookie_list = GetAllCookies(controlled_frame_partition);
    EXPECT_EQ(cookie_list.size(), 0UL);
    // Verify localStorage cleared.
    EXPECT_EQ(GetLocalStorageCount(guests[0]->GetGuestMainFrame()), 0);
  }
}

}  // namespace web_app

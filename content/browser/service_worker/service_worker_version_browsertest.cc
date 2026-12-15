// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/service_worker/service_worker_version.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/memory/ref_counted.h"
#include "base/metrics/statistics_recorder.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/task/task_traits.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "content/browser/service_worker/embedded_worker_instance.h"
#include "content/browser/service_worker/service_worker_client.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_context_core_observer.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/service_worker/service_worker_fetch_dispatcher.h"
#include "content/browser/service_worker/service_worker_host.h"
#include "content/browser/service_worker/service_worker_registration.h"
#include "content/browser/service_worker/service_worker_test_utils.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/child_process_host.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/common/content_client.h"
#include "content/public/common/result_codes.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/browsing_data_remover_test_util.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_content_browser_client.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "content/shell/browser/shell.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/net_errors.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_access_result.h"
#include "net/cookies/cookie_change_dispatcher.h"
#include "net/cookies/cookie_options.h"
#include "net/cookies/cookie_partition_key_collection.h"
#include "net/cookies/cookie_util.h"
#include "net/cookies/site_for_cookies.h"
#include "net/dns/mock_host_resolver.h"
#include "net/storage_access_api/status.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/url_loader_factory_builder.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/restricted_cookie_manager.mojom-test-utils.h"
#include "services/network/public/mojom/restricted_cookie_manager.mojom.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "storage/browser/test/blob_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/service_worker/embedded_worker_status.h"
#include "third_party/blink/public/common/service_worker/service_worker_status_code.h"
#include "third_party/blink/public/common/service_worker/service_worker_type_converters.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/blink/public/mojom/browser_interface_broker.mojom.h"
#include "third_party/blink/public/mojom/frame/policy_container.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_registration_options.mojom.h"
#include "url/origin.h"

using blink::mojom::CacheStorageError;

namespace content {

namespace {

using ::testing::Eq;
using ::testing::Pointee;

// V8ScriptRunner::setCacheTimeStamp() stores 16 byte data (marker + tag +
// timestamp).
const int kV8CacheTimeStampDataSize =
    sizeof(uint32_t) + sizeof(uint32_t) + sizeof(double);

struct FetchResult {
  blink::ServiceWorkerStatusCode status;
  ServiceWorkerFetchDispatcher::FetchEventResult result;
  blink::mojom::FetchAPIResponsePtr response;
  blink::mojom::ServiceWorkerFetchHandlerErrorsPtr errors;
};

void RunWithDelay(base::OnceClosure closure, base::TimeDelta delay) {
  base::RunLoop run_loop;
  GetUIThreadTaskRunner({})->PostDelayedTask(FROM_HERE,
                                             base::BindLambdaForTesting([&]() {
                                               std::move(closure).Run();
                                               run_loop.Quit();
                                             }),
                                             delay);
  run_loop.Run();
}

void ReceivePrepareResult(bool* is_prepared) {
  *is_prepared = true;
}

base::OnceClosure CreatePrepareReceiver(bool* is_prepared) {
  return base::BindOnce(&ReceivePrepareResult, is_prepared);
}

void ExpectRegisterResultAndRun(blink::ServiceWorkerStatusCode expected,
                                base::RepeatingClosure continuation,
                                blink::ServiceWorkerStatusCode actual) {
  EXPECT_EQ(expected, actual);
  continuation.Run();
}

void ExpectUnregisterResultAndRun(
    blink::ServiceWorkerStatusCode expected_status,
    base::RepeatingClosure continuation,
    blink::ServiceWorkerStatusCode actual_status) {
  EXPECT_EQ(expected_status, actual_status);
  continuation.Run();
}

class WorkerActivatedObserver
    : public ServiceWorkerContextCoreObserver,
      public base::RefCountedThreadSafe<WorkerActivatedObserver> {
 public:
  explicit WorkerActivatedObserver(ServiceWorkerContextWrapper* context)
      : context_(context) {}

  WorkerActivatedObserver(const WorkerActivatedObserver&) = delete;
  WorkerActivatedObserver& operator=(const WorkerActivatedObserver&) = delete;

  void Init() { context_->AddObserver(this); }
  // ServiceWorkerContextCoreObserver overrides.
  void OnVersionStateChanged(int64_t version_id,
                             const GURL& scope,
                             const blink::StorageKey& key,
                             ServiceWorkerVersion::Status) override {
    ASSERT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    const ServiceWorkerVersion* version = context_->GetLiveVersion(version_id);
    if (version->status() == ServiceWorkerVersion::ACTIVATED) {
      context_->RemoveObserver(this);
      version_id_ = version_id;
      registration_id_ = version->registration_id();
      run_loop_.Quit();
    }
  }
  void Wait() { run_loop_.Run(); }

  int64_t registration_id() { return registration_id_; }
  int64_t version_id() { return version_id_; }

 private:
  friend class base::RefCountedThreadSafe<WorkerActivatedObserver>;
  ~WorkerActivatedObserver() override = default;

  int64_t registration_id_ = blink::mojom::kInvalidServiceWorkerRegistrationId;
  int64_t version_id_ = blink::mojom::kInvalidServiceWorkerVersionId;

  base::RunLoop run_loop_;
  raw_ptr<ServiceWorkerContextWrapper> context_;
};

std::unique_ptr<net::test_server::HttpResponse>
VerifyServiceWorkerHeaderInRequest(
    const net::test_server::HttpRequest& request) {
  if (request.relative_url != "/service_worker/generated_sw.js")
    return nullptr;
  auto it = request.headers.find("Service-Worker");
  EXPECT_TRUE(it != request.headers.end());
  EXPECT_EQ("script", it->second);

  std::unique_ptr<net::test_server::BasicHttpResponse> http_response(
      new net::test_server::BasicHttpResponse());
  http_response->set_content_type("text/javascript");
  return std::move(http_response);
}

std::unique_ptr<net::test_server::HttpResponse> VerifySaveDataHeaderInRequest(
    const net::test_server::HttpRequest& request) {
  if (request.relative_url != "/service_worker/generated_sw.js")
    return nullptr;
  auto it = request.headers.find("Save-Data");
  EXPECT_NE(request.headers.end(), it);
  EXPECT_EQ("on", it->second);

  std::unique_ptr<net::test_server::BasicHttpResponse> http_response(
      new net::test_server::BasicHttpResponse());
  http_response->set_content_type("text/javascript");
  return std::move(http_response);
}

std::unique_ptr<net::test_server::HttpResponse>
VerifySaveDataHeaderNotInRequest(const net::test_server::HttpRequest& request) {
  if (request.relative_url != "/service_worker/generated_sw.js")
    return nullptr;
  auto it = request.headers.find("Save-Data");
  EXPECT_EQ(request.headers.end(), it);
  return std::make_unique<net::test_server::BasicHttpResponse>();
}

std::unique_ptr<ServiceWorkerVersion::MainScriptResponse>
CreateMainScriptResponse() {
  network::mojom::URLResponseHead response_head;
  const char data[] =
      "HTTP/1.1 200 OK\0"
      "Content-Type: application/javascript\0"
      "\0";
  response_head.headers =
      new net::HttpResponseHeaders(std::string(data, std::size(data)));
  return std::make_unique<ServiceWorkerVersion::MainScriptResponse>(
      response_head);
}

// Returns a unique script for each request, to test service worker update.
std::unique_ptr<net::test_server::HttpResponse> RequestHandlerForUpdateWorker(
    const net::test_server::HttpRequest& request) {
  static int counter = 0;

  if (request.relative_url != "/service_worker/update_worker.js")
    return nullptr;

  auto http_response = std::make_unique<net::test_server::BasicHttpResponse>();
  http_response->set_code(net::HTTP_OK);
  http_response->set_content(
      base::StringPrintf("// empty script. counter = %d\n", counter++));
  http_response->set_content_type("text/javascript");
  // Use a large max-age to test the browser cache.
  http_response->AddCustomHeader("Cache-Control", "max-age=31536000");
  return http_response;
}

// Returns a unique script for each request, to test service worker update.
std::unique_ptr<net::test_server::HttpResponse>
RequestHandlerForBigWorkerScript(const net::test_server::HttpRequest& request) {
  static int counter = 0;

  if (request.relative_url != "/service_worker/update_worker.js")
    return nullptr;

  auto http_response = std::make_unique<net::test_server::BasicHttpResponse>();
  http_response->set_code(net::HTTP_OK);
  std::string script =
      base::StringPrintf("// empty script. counter = %d\n// ", counter++);
  script.resize(1E6, 'x');
  http_response->set_content(std::move(script));
  http_response->set_content_type("text/javascript");
  return http_response;
}

// Returns a response with Cross-Origin-Embedder-Policy header matching with
// |coep|.
std::unique_ptr<net::test_server::HttpResponse>
RequestHandlerForWorkerScriptWithCoep(
    std::optional<network::mojom::CrossOriginEmbedderPolicyValue> coep,
    const net::test_server::HttpRequest& request) {
  static int counter = 0;
  if (request.relative_url != "/service_worker/generated")
    return nullptr;
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content(
      base::StringPrintf("// empty. counter = %d\n", counter++));
  response->set_content_type("text/javascript");
  if (coep.has_value()) {
    std::string header_value =
        coep.value() == network::mojom::CrossOriginEmbedderPolicyValue::kNone
            ? "none"
            : "require-corp";
    response->AddCustomHeader("Cross-Origin-Embedder-Policy", header_value);
  }
  return response;
}

network::CrossOriginEmbedderPolicy CrossOriginEmbedderPolicyRequireCorp() {
  network::CrossOriginEmbedderPolicy out;
  out.value = network::mojom::CrossOriginEmbedderPolicyValue::kRequireCorp;
  return out;
}

}  // namespace

class ConsoleListener : public EmbeddedWorkerInstance::Listener {
 public:
  void OnReportConsoleMessage(blink::mojom::ConsoleMessageSource source,
                              blink::mojom::ConsoleMessageLevel message_level,
                              const std::u16string& message,
                              int line_number,
                              const GURL& source_url) override {
    DCHECK_CURRENTLY_ON(BrowserThread::UI);
    messages_.push_back(message);
    if (messages_.size() == expected_message_count_) {
      DCHECK(quit_);
      std::move(quit_).Run();
    }
  }

  void WaitForConsoleMessages(size_t expected_message_count) {
    DCHECK_CURRENTLY_ON(BrowserThread::UI);
    if (messages_.size() >= expected_message_count)
      return;

    expected_message_count_ = expected_message_count;
    base::RunLoop console_run_loop;
    quit_ = console_run_loop.QuitClosure();
    console_run_loop.Run();

    ASSERT_EQ(messages_.size(), expected_message_count);
  }

  const std::vector<std::u16string>& messages() const { return messages_; }

 private:
  std::vector<std::u16string> messages_;
  size_t expected_message_count_ = 0;
  base::OnceClosure quit_;
};

class ServiceWorkerVersionBrowserTest : public ContentBrowserTest {
 public:
  using self = ServiceWorkerVersionBrowserTest;

  ~ServiceWorkerVersionBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    StoragePartition* partition = shell()
                                      ->web_contents()
                                      ->GetBrowserContext()
                                      ->GetDefaultStoragePartition();
    wrapper_ = base::WrapRefCounted(static_cast<ServiceWorkerContextWrapper*>(
        partition->GetServiceWorkerContext()));
  }

  void TearDownOnMainThread() override {
    wrapper_.reset();
    service_worker_client_keep_alive_.clear();
  }

  blink::ServiceWorkerStatusCode Install(
      const std::string& worker_url,
      blink::mojom::ScriptType script_type =
          blink::mojom::ScriptType::kClassic) {
    SetUpRegistrationWithScriptType(worker_url, script_type);
    blink::ServiceWorkerStatusCode status;

    // Start the worker.
    base::RunLoop start_run_loop;
    version_->RunAfterStartWorker(
        ServiceWorkerMetrics::EventType::INSTALL,
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode start_status) {
              ASSERT_EQ(start_status, blink::ServiceWorkerStatusCode::kOk);
              start_run_loop.Quit();
            }));
    start_run_loop.Run();

    // Dispatch install event.
    base::RunLoop install_run_loop;
    DispatchInstallEvent(base::BindLambdaForTesting(
        [&](blink::ServiceWorkerStatusCode install_status) {
          status = install_status;
          install_run_loop.Quit();
        }));
    install_run_loop.Run();

    // Stop the worker.
    base::RunLoop stop_run_loop;
    StopWorker(stop_run_loop.QuitClosure());
    stop_run_loop.Run();

    return status;
  }

  blink::ServiceWorkerStatusCode Activate() {
    blink::ServiceWorkerStatusCode status;
    base::RunLoop run_loop;
    version_->RunAfterStartWorker(
        ServiceWorkerMetrics::EventType::ACTIVATE,
        base::BindOnce(&ServiceWorkerVersionBrowserTest::DispatchActivateEvent,
                       base::Unretained(this),
                       base::BindLambdaForTesting(
                           [&](blink::ServiceWorkerStatusCode actual_status) {
                             status = actual_status;
                             run_loop.Quit();
                           })));
    run_loop.Run();
    return status;
  }

  void FetchOnRegisteredWorker(
      const std::string& path,
      ServiceWorkerFetchDispatcher::FetchEventResult* result,
      blink::mojom::FetchAPIResponsePtr* response,
      blink::mojom::ServiceWorkerFetchHandlerErrorsPtr* errors = nullptr) {
    FetchOnRegisteredWorker(path, "", result, response, errors);
  }

  void FetchOnRegisteredWorker(
      const std::string& path,
      const std::string& range_header,
      ServiceWorkerFetchDispatcher::FetchEventResult* result,
      blink::mojom::FetchAPIResponsePtr* response,
      blink::mojom::ServiceWorkerFetchHandlerErrorsPtr* errors = nullptr) {
    bool prepare_result = false;
    FetchResult fetch_result;
    fetch_result.status = blink::ServiceWorkerStatusCode::kErrorFailed;
    base::RunLoop fetch_run_loop;
    Fetch(fetch_run_loop.QuitClosure(), path, range_header, &prepare_result,
          &fetch_result);
    fetch_run_loop.Run();
    ASSERT_TRUE(prepare_result);
    *result = fetch_result.result;
    *response = std::move(fetch_result.response);
    if (errors) {
      *errors = std::move(fetch_result.errors);
    }
    ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk, fetch_result.status);
  }

  void SetUpRegistration(const std::string& worker_url) {
    SetUpRegistrationWithScriptType(worker_url,
                                    blink::mojom::ScriptType::kClassic);
  }

  void SetUpRegistrationWithScriptType(const std::string& worker_url,
                                       blink::mojom::ScriptType script_type) {
    ASSERT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    const GURL scope = embedded_test_server()->GetURL("/service_worker/");
    blink::mojom::ServiceWorkerRegistrationOptions options;
    options.scope = scope;
    options.type = script_type;
    registration_ = CreateNewServiceWorkerRegistration(
        wrapper()->context()->registry(), options,
        blink::StorageKey::CreateFirstParty(url::Origin::Create(scope)));
    // Set the update check time to avoid triggering updates in the middle of
    // tests.
    registration_->set_last_update_check(base::Time::Now());

    version_ = CreateNewServiceWorkerVersion(
        wrapper()->context()->registry(), registration_.get(),
        embedded_test_server()->GetURL(worker_url), script_type);
    // Make the registration findable via storage functions.
    wrapper()->context()->registry().NotifyInstallingRegistration(
        registration_.get());
  }

  void TimeoutWorker() {
    ASSERT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    EXPECT_TRUE(version_->timeout_timer_.IsRunning());
    version_->SimulatePingTimeoutForTesting();
  }

  void AddControllee() {
    ASSERT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    const GURL url = embedded_test_server()->GetURL("/service_worker/host");
    ScopedServiceWorkerClient service_worker_client =
        CreateServiceWorkerClient(wrapper()->context(), url);
    service_worker_client->SetControllerRegistration(
        registration_, false /* notify_controllerchange */);
    service_worker_client_keep_alive_.push_back(
        std::move(service_worker_client));
  }

  void AddWaitingWorker(const std::string& worker_url) {
    ASSERT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    scoped_refptr<ServiceWorkerVersion> waiting_version(
        CreateNewServiceWorkerVersion(
            wrapper()->context()->registry(), registration_.get(),
            embedded_test_server()->GetURL(worker_url),
            blink::mojom::ScriptType::kClassic));
    waiting_version->set_fetch_handler_type(
        ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
    waiting_version->SetStatus(ServiceWorkerVersion::INSTALLED);
    registration_->SetWaitingVersion(waiting_version.get());
    registration_->ActivateWaitingVersionWhenReady();
  }

  blink::ServiceWorkerStatusCode StartWorker() {
    base::RunLoop run_loop;
    blink::ServiceWorkerStatusCode status;
    StartWorkerAsync(base::BindLambdaForTesting(
        [&](blink::ServiceWorkerStatusCode actual_status) {
          status = actual_status;
          run_loop.Quit();
        }));
    run_loop.Run();
    return status;
  }

  void StopWorker() {
    ASSERT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    base::RunLoop stop_run_loop;
    StopWorker(stop_run_loop.QuitClosure());
    stop_run_loop.Run();
  }

  void StoreRegistration(int64_t version_id,
                         blink::ServiceWorkerStatusCode expected_status) {
    ASSERT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    base::RunLoop run_loop;
    blink::ServiceWorkerStatusCode status;
    ServiceWorkerVersion* version =
        wrapper()->context()->GetLiveVersion(version_id);
    wrapper()->context()->registry().StoreRegistration(
        registration_.get(), version,
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode actual_status) {
              ASSERT_EQ(actual_status, expected_status);
              status = actual_status;
              run_loop.Quit();
            }));
    run_loop.Run();

    wrapper()->context()->registry().NotifyDoneInstallingRegistration(
        registration_.get(), version_.get(), status);
  }

  void UpdateRegistration(int64_t registration_id,
                          blink::ServiceWorkerStatusCode* out_status,
                          bool* out_update_found) {
    DCHECK_CURRENTLY_ON(BrowserThread::UI);
    base::RunLoop run_loop;
    scoped_refptr<ServiceWorkerRegistration> registration =
        wrapper()->context()->GetLiveRegistration(registration_id);
    ASSERT_TRUE(registration);
    auto fetch_client_settings_object =
        blink::mojom::FetchClientSettingsObject::New();
    fetch_client_settings_object->policy_container_policies =
        blink::mojom::PolicyContainerPolicies::New();
    wrapper()->context()->UpdateServiceWorker(
        registration.get(), false /* force_bypass_cache */,
        false /* skip_script_comparison */,
        std::move(fetch_client_settings_object),
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status,
                                       const std::string& message,
                                       int64_t registration_id) {
          ASSERT_EQ(wrapper()->context()->GetLiveRegistration(registration_id),
                    registration);
          *out_status = status;
          *out_update_found = !!registration->installing_version();
          run_loop.Quit();
        }));

    run_loop.Run();
  }

  blink::ServiceWorkerStatusCode FindRegistrationForId(
      int64_t id,
      const blink::StorageKey& key) {
    DCHECK_CURRENTLY_ON(BrowserThread::UI);
    blink::ServiceWorkerStatusCode status =
        blink::ServiceWorkerStatusCode::kErrorFailed;
    base::RunLoop run_loop;
    wrapper()->context()->registry().FindRegistrationForId(
        id, key,
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode actual_status,
                scoped_refptr<ServiceWorkerRegistration> registration) {
              status = actual_status;
              run_loop.Quit();
            }));
    run_loop.Run();
    return status;
  }

  void StartWorkerAsync(
      base::OnceCallback<void(blink::ServiceWorkerStatusCode status)>
          callback) {
    ASSERT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    version_->SetMainScriptResponse(CreateMainScriptResponse());
    version_->StartWorker(ServiceWorkerMetrics::EventType::UNKNOWN,
                          std::move(callback));
  }

  void DispatchInstallEvent(
      base::OnceCallback<void(blink::ServiceWorkerStatusCode status)>
          callback) {
    ASSERT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    ASSERT_EQ(blink::EmbeddedWorkerStatus::kRunning,
              version_->running_status());
    version_->SetStatus(ServiceWorkerVersion::INSTALLING);

    auto callback_pair = base::SplitOnceCallback(std::move(callback));
    ServiceWorkerRequestId request_id = version_->StartRequest(
        ServiceWorkerMetrics::EventType::INSTALL,
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode error_status) {
              std::move(callback_pair.first).Run(error_status);
            }));
    version_->endpoint()->DispatchInstallEvent(base::BindOnce(
        &ServiceWorkerVersionBrowserTest::ReceiveInstallEvent,
        base::Unretained(this), std::move(callback_pair.second), request_id));
  }

  void ReceiveInstallEvent(ServiceWorkerVersion::StatusCallback callback,
                           ServiceWorkerRequestId request_id,
                           blink::mojom::ServiceWorkerEventStatus status,
                           uint32_t fetch_count) {
    version_->FinishRequestWithFetchCount(
        request_id, status == blink::mojom::ServiceWorkerEventStatus::COMPLETED,
        fetch_count);

    if (callback) {
      std::move(callback).Run(
          mojo::ConvertTo<blink::ServiceWorkerStatusCode>(status));
    }
  }

  void Store(base::OnceClosure done,
             std::optional<blink::ServiceWorkerStatusCode>* result,
             int64_t version_id) {
    ASSERT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
  }

  void DispatchActivateEvent(
      ServiceWorkerVersion::StatusCallback callback,
      blink::ServiceWorkerStatusCode start_worker_status) {
    ASSERT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk, start_worker_status);
    version_->SetStatus(ServiceWorkerVersion::ACTIVATING);
    registration_->SetActiveVersion(version_.get());
    // Using CreateSimpleEventCallback() causes `callback` to be
    // called when the event finishes successfully, even though
    // it is called the "error callback" to StartRequest().
    // TODO(crbug.com/40792768): Clean up the callback handling for
    // StartRequest().
    ServiceWorkerRequestId request_id = version_->StartRequest(
        ServiceWorkerMetrics::EventType::ACTIVATE, std::move(callback));
    version_->endpoint()->DispatchActivateEvent(
        version_->CreateSimpleEventCallback(request_id));
  }

  void Fetch(base::OnceClosure done,
             const std::string& path,
             const std::string& range_header,
             bool* prepare_result,
             FetchResult* result) {
    ASSERT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
    GURL url = embedded_test_server()->GetURL(path);
    network::mojom::RequestDestination destination =
        network::mojom::RequestDestination::kDocument;
    base::OnceClosure prepare_callback = CreatePrepareReceiver(prepare_result);
    ServiceWorkerFetchDispatcher::FetchCallback fetch_callback =
        CreateResponseReceiver(std::move(done), result);
    auto request = blink::mojom::FetchAPIRequest::New();
    request->url = url;
    request->method = "GET";
    if (!range_header.empty()) {
      request->headers[net::HttpRequestHeaders::kRange] = range_header;
    }
    fetch_dispatcher_ = std::make_unique<ServiceWorkerFetchDispatcher>(
        std::move(request), destination, std::string() /* client_id */,
        std::string() /* resulting_client_id */, version_,
        std::move(prepare_callback), std::move(fetch_callback));
    fetch_dispatcher_->Run();
  }

  base::Time GetLastUpdateCheck(int64_t registration_id) {
    scoped_refptr<ServiceWorkerRegistration> registration =
        wrapper()->context()->GetLiveRegistration(registration_id);
    return registration->last_update_check();
  }

  void SetLastUpdateCheck(int64_t registration_id,
                          base::Time last_update_time) {
    ASSERT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    scoped_refptr<ServiceWorkerRegistration> registration =
        wrapper()->context()->GetLiveRegistration(registration_id);
    ASSERT_TRUE(registration);
    registration->set_last_update_check(last_update_time);
  }

  // Contrary to the style guide, the output parameter of this function comes
  // before input parameters so Bind can be used on it to create a FetchCallback
  // to pass to DispatchFetchEvent.
  void ReceiveFetchResult(
      base::OnceClosure quit,
      FetchResult* out_result,
      blink::ServiceWorkerStatusCode actual_status,
      ServiceWorkerFetchDispatcher::FetchEventResult actual_result,
      blink::mojom::FetchAPIResponsePtr actual_response,
      blink::mojom::ServiceWorkerStreamHandlePtr /* stream */,
      blink::mojom::ServiceWorkerFetchEventTimingPtr /* timing */,
      blink::mojom::ServiceWorkerFetchHandlerErrorsPtr actual_errors,
      scoped_refptr<ServiceWorkerVersion> worker) {
    ASSERT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    ASSERT_TRUE(fetch_dispatcher_);
    fetch_dispatcher_.reset();
    out_result->status = actual_status;
    out_result->result = actual_result;
    out_result->response = std::move(actual_response);
    out_result->errors = std::move(actual_errors);
    if (quit)
      std::move(quit).Run();
  }

  ServiceWorkerFetchDispatcher::FetchCallback CreateResponseReceiver(
      base::OnceClosure quit,
      FetchResult* result) {
    return base::BindOnce(&self::ReceiveFetchResult, base::Unretained(this),
                          std::move(quit), result);
  }

  void StopWorker(base::OnceClosure done) {
    ASSERT_TRUE(version_.get());
    version_->StopWorker(std::move(done));
  }

  void SetActiveVersion(ServiceWorkerRegistration* registration,
                        ServiceWorkerVersion* version) {
    version->set_fetch_handler_type(
        ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
    version->SetStatus(ServiceWorkerVersion::ACTIVATED);
    registration->SetActiveVersion(version);
  }

  void SetResources(
      ServiceWorkerVersion* version,
      std::unique_ptr<
          std::vector<storage::mojom::ServiceWorkerResourceRecordPtr>>
          resources) {
    version->script_cache_map()->resource_map_.clear();
    version->script_cache_map()->SetResources(*resources);
  }

  // Starts the test server and navigates the renderer to an empty page. Call
  // this after adding all request handlers to the test server. Adding handlers
  // after the test server has started is not allowed.
  void StartServerAndNavigateToSetup() {
    DCHECK_CURRENTLY_ON(BrowserThread::UI);
    embedded_test_server()->StartAcceptingConnections();

    // Navigate to the page to set up a renderer page (where we can embed
    // a worker).
    NavigateToURLBlockUntilNavigationsComplete(
        shell(), embedded_test_server()->GetURL("/service_worker/empty.html"),
        1);
  }

  ServiceWorkerContextWrapper* wrapper() { return wrapper_.get(); }
  ServiceWorkerContext* public_context() { return wrapper(); }

 protected:
  scoped_refptr<ServiceWorkerRegistration> registration_;
  scoped_refptr<ServiceWorkerVersion> version_;
  scoped_refptr<ServiceWorkerContextWrapper> wrapper_;
  std::unique_ptr<ServiceWorkerFetchDispatcher> fetch_dispatcher_;
  std::vector<ScopedServiceWorkerClient> service_worker_client_keep_alive_;
};

class WaitForLoaded : public EmbeddedWorkerInstance::Listener {
 public:
  explicit WaitForLoaded(base::OnceClosure quit) : quit_(std::move(quit)) {}

  void OnScriptEvaluationStart() override {
    DCHECK_CURRENTLY_ON(BrowserThread::UI);
    DCHECK(quit_);
    std::move(quit_).Run();
  }

 private:
  base::OnceClosure quit_;
};

class MockContentBrowserClient : public ContentBrowserTestContentBrowserClient {
 public:
  MockContentBrowserClient() : data_saver_enabled_(false) {}

  ~MockContentBrowserClient() override = default;

  void set_data_saver_enabled(bool enabled) { data_saver_enabled_ = enabled; }

  // ContentBrowserClient overrides:
  bool IsDataSaverEnabled(BrowserContext* context) override {
    return data_saver_enabled_;
  }

  void OverrideWebPreferences(WebContents* web_contents,
                              SiteInstance& main_frame_site,
                              blink::web_pref::WebPreferences* prefs) override {
    prefs->data_saver_enabled = data_saver_enabled_;
  }

 private:
  bool data_saver_enabled_;
};

// An observer that waits for the version to stop.
class StopObserver : public ServiceWorkerVersion::Observer {
 public:
  explicit StopObserver(base::OnceClosure quit_closure)
      : quit_closure_(std::move(quit_closure)) {}

  void OnRunningStateChanged(ServiceWorkerVersion* version) override {
    if (version->running_status() == blink::EmbeddedWorkerStatus::kStopped) {
      std::move(quit_closure_).Run();
    }
  }

 private:
  base::OnceClosure quit_closure_;
};

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest, StartAndStop) {
  StartServerAndNavigateToSetup();
  SetUpRegistration("/service_worker/worker.js");

  // Start a worker.
  ASSERT_EQ(StartWorker(), blink::ServiceWorkerStatusCode::kOk);

  // Stop the worker.
  base::RunLoop stop_run_loop;
  StopWorker(stop_run_loop.QuitClosure());
  stop_run_loop.Run();
}

// TODO(lunalu): remove this test when blink side use counter is removed
// (crbug.com/811948).
IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       DropCountsOnBlinkUseCounter) {
  StartServerAndNavigateToSetup();
  SetUpRegistration("/service_worker/worker.js");

  // Start a worker.
  ASSERT_EQ(StartWorker(), blink::ServiceWorkerStatusCode::kOk);

  // Expect no PageVisits count.
  EXPECT_EQ(nullptr, base::StatisticsRecorder::FindHistogram(
                         "Blink.UseCounter.Features"));

  // Stop the worker.
  base::RunLoop stop_run_loop;
  StopWorker(stop_run_loop.QuitClosure());
  stop_run_loop.Run();
  // Expect no PageVisits count.
  EXPECT_EQ(nullptr, base::StatisticsRecorder::FindHistogram(
                         "Blink.UseCounter.Features"));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest, StartNotFound) {
  StartServerAndNavigateToSetup();
  SetUpRegistration("/service_worker/nonexistent.js");

  // Start a worker for nonexistent URL.
  EXPECT_EQ(StartWorker(), blink::ServiceWorkerStatusCode::kErrorNetwork);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest, ReadResourceFailure) {
  StartServerAndNavigateToSetup();

  // Create a registration with an active version.
  SetUpRegistration("/service_worker/worker.js");
  SetActiveVersion(registration_.get(), version_.get());

  // Add a non-existent resource to the version.
  auto records = std::make_unique<
      std::vector<storage::mojom::ServiceWorkerResourceRecordPtr>>();
  records->push_back(storage::mojom::ServiceWorkerResourceRecord::New(
      30, version_->script_url(), base::ByteSize(100), /*sha256_checksum=*/""));
  SetResources(version_.get(), std::move(records));

  // Store the registration.
  StoreRegistration(version_->version_id(),
                    blink::ServiceWorkerStatusCode::kOk);

  // Start the worker. We'll fail to read the resource.
  EXPECT_EQ(StartWorker(), blink::ServiceWorkerStatusCode::kErrorDiskCache);
  EXPECT_EQ(ServiceWorkerVersion::REDUNDANT, version_->status());

  // The registration should be deleted from storage.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorNotFound,
            FindRegistrationForId(registration_->id(), registration_->key()));
  EXPECT_TRUE(registration_->is_uninstalled());
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       ReadResourceFailure_WaitingWorker) {
  StartServerAndNavigateToSetup();
  // Create a registration and active version.
  ASSERT_EQ(Install("/service_worker/worker.js"),
            blink::ServiceWorkerStatusCode::kOk);
  ASSERT_EQ(Activate(), blink::ServiceWorkerStatusCode::kOk);
  ASSERT_TRUE(registration_->active_version());

  // Give the version a controllee.
  AddControllee();

  // Set a non-existent resource to the version.
  auto records1 = std::make_unique<
      std::vector<storage::mojom::ServiceWorkerResourceRecordPtr>>();
  records1->push_back(storage::mojom::ServiceWorkerResourceRecord::New(
      30, version_->script_url(), base::ByteSize(100), /*sha256_checksum=*/""));
  SetResources(version_.get(), std::move(records1));

  // Make a waiting version and store it.
  AddWaitingWorker("/service_worker/worker.js");
  auto records2 = std::make_unique<
      std::vector<storage::mojom::ServiceWorkerResourceRecordPtr>>();
  records2->push_back(storage::mojom::ServiceWorkerResourceRecord::New(
      31, version_->script_url(), base::ByteSize(100), /*sha256_checksum=*/""));
  SetResources(registration_->waiting_version(), std::move(records2));
  StoreRegistration(registration_->waiting_version()->version_id(),
                    blink::ServiceWorkerStatusCode::kOk);

  // Start the broken worker. We'll fail to read from disk and the worker should
  // be doomed.
  StopWorker();  // in case it's already running
  EXPECT_EQ(StartWorker(), blink::ServiceWorkerStatusCode::kErrorDiskCache);
  EXPECT_EQ(ServiceWorkerVersion::REDUNDANT, version_->status());

  // The whole registration should be deleted from storage even though the
  // waiting version was not the broken one.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorNotFound,
            FindRegistrationForId(registration_->id(), registration_->key()));
  EXPECT_TRUE(registration_->is_uninstalled());
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest, Install) {
  StartServerAndNavigateToSetup();
  EXPECT_EQ(Install("/service_worker/worker.js"),
            blink::ServiceWorkerStatusCode::kOk);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       InstallWithWaitUntil_Fulfilled) {
  StartServerAndNavigateToSetup();
  EXPECT_EQ(Install("/service_worker/worker_install_fulfilled.js"),
            blink::ServiceWorkerStatusCode::kOk);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       InstallWithFetchHandler) {
  StartServerAndNavigateToSetup();
  ASSERT_EQ(Install("/service_worker/fetch_event.js"),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(ServiceWorkerVersion::FetchHandlerExistence::EXISTS,
            version_->fetch_handler_existence());
  EXPECT_EQ(ServiceWorkerVersion::FetchHandlerType::kNotSkippable,
            version_->fetch_handler_type());
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       InstallWithoutFetchHandler) {
  StartServerAndNavigateToSetup();
  ASSERT_EQ(Install("/service_worker/worker.js"),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(ServiceWorkerVersion::FetchHandlerExistence::DOES_NOT_EXIST,
            version_->fetch_handler_existence());
  EXPECT_EQ(ServiceWorkerVersion::FetchHandlerType::kNoHandler,
            version_->fetch_handler_type());
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       InstallEmptyFetchHandler) {
  StartServerAndNavigateToSetup();
  ASSERT_EQ(Install("/service_worker/empty_fetch_event.js"),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(ServiceWorkerVersion::FetchHandlerExistence::EXISTS,
            version_->fetch_handler_existence());
  EXPECT_EQ(ServiceWorkerVersion::FetchHandlerType::kEmptyFetchHandler,
            version_->fetch_handler_type());
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       NonFunctionFetchHandler) {
  StartServerAndNavigateToSetup();
  ASSERT_EQ(Install("/service_worker/non_function_fetch_event.js"),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(ServiceWorkerVersion::FetchHandlerExistence::EXISTS,
            version_->fetch_handler_existence());
  EXPECT_EQ(ServiceWorkerVersion::FetchHandlerType::kNotSkippable,
            version_->fetch_handler_type());
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       NonFunctionFetchHandlerWithHandleEventProperty) {
  StartServerAndNavigateToSetup();
  ASSERT_EQ(
      Install("/service_worker/fetch_event_with_handle_event_property.js"),
      blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(ServiceWorkerVersion::FetchHandlerExistence::EXISTS,
            version_->fetch_handler_existence());
  EXPECT_EQ(ServiceWorkerVersion::FetchHandlerType::kNotSkippable,
            version_->fetch_handler_type());
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       RemoveFetchEventListenersInGet) {
  StartServerAndNavigateToSetup();
  ASSERT_EQ(Install("/service_worker/fetch_event_object_removing_itself.js"),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(ServiceWorkerVersion::FetchHandlerExistence::EXISTS,
            version_->fetch_handler_existence());
  EXPECT_EQ(ServiceWorkerVersion::FetchHandlerType::kNotSkippable,
            version_->fetch_handler_type());
}

// Check that fetch event handler added in the install event should result in a
// service worker that doesn't count as having a fetch event handler.
IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       FetchHandlerSetInInstallEvent) {
  StartServerAndNavigateToSetup();
  ASSERT_EQ(Install("/service_worker/fetch_event_set_in_install_event.js"),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(ServiceWorkerVersion::FetchHandlerExistence::DOES_NOT_EXIST,
            version_->fetch_handler_existence());
}

// Check that ServiceWorker script requests set a "Service-Worker: script"
// header.
IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       ServiceWorkerScriptHeader) {
  embedded_test_server()->RegisterRequestHandler(
      base::BindRepeating(&VerifyServiceWorkerHeaderInRequest));
  StartServerAndNavigateToSetup();
  EXPECT_EQ(Install("/service_worker/generated_sw.js"),
            blink::ServiceWorkerStatusCode::kOk);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       Activate_NoEventListener) {
  StartServerAndNavigateToSetup();
  ASSERT_EQ(Install("/service_worker/worker.js"),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(Activate(), blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(ServiceWorkerVersion::ACTIVATING, version_->status());
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest, Activate_Rejected) {
  StartServerAndNavigateToSetup();
  ASSERT_EQ(Install("/service_worker/worker_activate_rejected.js"),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(Activate(),
            blink::ServiceWorkerStatusCode::kErrorEventWaitUntilRejected);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       InstallWithWaitUntil_Rejected) {
  StartServerAndNavigateToSetup();
  EXPECT_EQ(Install("/service_worker/worker_install_rejected.js"),
            blink::ServiceWorkerStatusCode::kErrorEventWaitUntilRejected);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       InstallWithWaitUntil_RejectConsoleMessage) {
  StartServerAndNavigateToSetup();
  SetUpRegistration("/service_worker/worker_install_rejected.js");

  ConsoleListener console_listener;
  version_->embedded_worker()->AddObserver(&console_listener);

  // Start the worker.
  ASSERT_EQ(StartWorker(), blink::ServiceWorkerStatusCode::kOk);

  // Dispatch install.
  base::RunLoop run_loop;
  DispatchInstallEvent(
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        EXPECT_EQ(status,
                  blink::ServiceWorkerStatusCode::kErrorEventWaitUntilRejected);
        run_loop.Quit();
      }));

  const std::u16string expected = u"Rejecting oninstall event";
  console_listener.WaitForConsoleMessages(1);
  run_loop.Run();

  ASSERT_NE(std::u16string::npos,
            console_listener.messages()[0].find(expected));
  version_->embedded_worker()->RemoveObserver(&console_listener);
}

// Tests starting an installed classic service worker while offline.
IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       StartInstalledClassicScriptWhileOffline) {
  StartServerAndNavigateToSetup();

  // Install a service worker.
  EXPECT_EQ(Install("/service_worker/worker_with_one_import.js",
                    blink::mojom::ScriptType::kClassic),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());

  // Emulate offline by stopping the test server.
  EXPECT_TRUE(embedded_test_server()->ShutdownAndWaitUntilComplete());
  EXPECT_FALSE(embedded_test_server()->Started());

  // Restart the worker while offline.
  EXPECT_EQ(StartWorker(), blink::ServiceWorkerStatusCode::kOk);
}

// Tests starting an installed module service worker while offline.
IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       StartInstalledModuleScriptWhileOffline) {
  StartServerAndNavigateToSetup();

  // Install a service worker.
  ASSERT_EQ(Install("/service_worker/static_import_worker.js",
                    blink::mojom::ScriptType::kModule),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());

  // Emulate offline by stopping the test server.
  EXPECT_TRUE(embedded_test_server()->ShutdownAndWaitUntilComplete());
  EXPECT_FALSE(embedded_test_server()->Started());

  // Restart the worker while offline.
  EXPECT_EQ(StartWorker(), blink::ServiceWorkerStatusCode::kOk);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest, TimeoutStartingWorker) {
  StartServerAndNavigateToSetup();
  SetUpRegistration("/service_worker/while_true_worker.js");

  // Start a worker, waiting until the script is loaded.
  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop start_run_loop;
  base::RunLoop load_run_loop;
  WaitForLoaded wait_for_load(load_run_loop.QuitClosure());
  version_->embedded_worker()->AddObserver(&wait_for_load);

  StartWorkerAsync(base::BindLambdaForTesting(
      [&](blink::ServiceWorkerStatusCode actual_status) {
        status = actual_status;
        start_run_loop.Quit();
      }));

  load_run_loop.Run();
  version_->embedded_worker()->RemoveObserver(&wait_for_load);

  // The script has loaded but start has not completed yet.
  ASSERT_FALSE(status);
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStarting, version_->running_status());

  // Simulate execution timeout. Use a delay to prevent killing the worker
  // before it's started execution.
  RunWithDelay(base::BindOnce(&self::TimeoutWorker, base::Unretained(this)),
               base::Milliseconds(100));
  start_run_loop.Run();

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout, status.value());
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest, TimeoutWorkerInEvent) {
  StartServerAndNavigateToSetup();
  SetUpRegistration("/service_worker/while_true_in_install_worker.js");

  // Start a worker.
  ASSERT_EQ(StartWorker(), blink::ServiceWorkerStatusCode::kOk);

  // Dispatch an event.
  base::RunLoop install_run_loop;
  blink::ServiceWorkerStatusCode status;
  DispatchInstallEvent(base::BindLambdaForTesting(
      [&](blink::ServiceWorkerStatusCode actual_status) {
        status = actual_status;
        install_run_loop.Quit();
      }));

  // Simulate execution timeout. Use a delay to prevent killing the worker
  // before it's started execution.
  RunWithDelay(base::BindOnce(&self::TimeoutWorker, base::Unretained(this)),
               base::Milliseconds(100));
  install_run_loop.Run();

  // Terminating a worker, even one in an infinite loop, is treated as if
  // waitUntil was rejected in the renderer code.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorEventWaitUntilRejected,
            status);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest, FetchEvent_Response) {
  StartServerAndNavigateToSetup();
  ServiceWorkerFetchDispatcher::FetchEventResult result;
  blink::mojom::FetchAPIResponsePtr response;
  ASSERT_EQ(Install("/service_worker/fetch_event.js"),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(Activate(), blink::ServiceWorkerStatusCode::kOk);

  FetchOnRegisteredWorker("/service_worker/empty.html", &result, &response);
  ASSERT_EQ(ServiceWorkerFetchDispatcher::FetchEventResult::kGotResponse,
            result);
  EXPECT_EQ(301, response->status_code);
  EXPECT_EQ("Moved Permanently", response->status_text);
  // The response is created from blob, in which case we don't set the
  // response source for now.
  EXPECT_EQ(network::mojom::FetchResponseSource::kUnspecified,
            response->response_source);
  base::flat_map<std::string, std::string> expected_headers;
  expected_headers["content-language"] = "fi";
  expected_headers["content-type"] = "text/html; charset=UTF-8";
  EXPECT_EQ(expected_headers, response->headers);

  mojo::Remote<blink::mojom::Blob> blob(std::move(response->blob->blob));
  EXPECT_EQ("This resource is gone. Gone, gone, gone.",
            storage::BlobToString(blob.get()));
}

#if BUILDFLAG(IS_ANDROID)
#define MAYBE_FetchEvent_ResponseNetwork DISABLED_FetchEvent_ResponseNetwork
#else
#define MAYBE_FetchEvent_ResponseNetwork FetchEvent_ResponseNetwork
#endif
// Tests for response type when a service worker does respondWith(fetch()).
IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       MAYBE_FetchEvent_ResponseNetwork) {
  const char* kPath = "/service_worker/http_cache.html";

  StartServerAndNavigateToSetup();
  ServiceWorkerFetchDispatcher::FetchEventResult result;
  blink::mojom::FetchAPIResponsePtr response1;
  blink::mojom::FetchAPIResponsePtr response2;
  ASSERT_EQ(Install("/service_worker/fetch_event_respond_with_fetch.js"),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(Activate(), blink::ServiceWorkerStatusCode::kOk);

  // The first fetch() response should come from network.
  FetchOnRegisteredWorker(kPath, &result, &response1);
  ASSERT_EQ(ServiceWorkerFetchDispatcher::FetchEventResult::kGotResponse,
            result);
  EXPECT_FALSE(response1->cache_storage_cache_name.has_value());
  EXPECT_EQ(network::mojom::FetchResponseSource::kNetwork,
            response1->response_source);

  // The second fetch() response should come from HttpCache.
  FetchOnRegisteredWorker(kPath, &result, &response2);
  ASSERT_EQ(ServiceWorkerFetchDispatcher::FetchEventResult::kGotResponse,
            result);
  EXPECT_EQ(response1->status_code, response2->status_code);
  EXPECT_EQ(response1->status_text, response2->status_text);
  EXPECT_EQ(response1->response_time, response2->response_time);
  EXPECT_EQ(network::mojom::FetchResponseSource::kHttpCache,
            response2->response_source);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       FetchEvent_ResponseViaCache) {
  const char* kPath = "/service_worker/empty.html";
  StartServerAndNavigateToSetup();
  ServiceWorkerFetchDispatcher::FetchEventResult result;
  blink::mojom::FetchAPIResponsePtr response1;
  blink::mojom::FetchAPIResponsePtr response2;
  ASSERT_EQ(Install("/service_worker/fetch_event_response_via_cache.js"),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(Activate(), blink::ServiceWorkerStatusCode::kOk);

  // The first fetch() response should come from network.
  FetchOnRegisteredWorker(kPath, &result, &response1);
  ASSERT_EQ(ServiceWorkerFetchDispatcher::FetchEventResult::kGotResponse,
            result);
  EXPECT_FALSE(response1->cache_storage_cache_name.has_value());
  EXPECT_EQ(network::mojom::FetchResponseSource::kNetwork,
            response1->response_source);

  // The second fetch() response should come from CacheStorage.
  FetchOnRegisteredWorker(kPath, &result, &response2);
  ASSERT_EQ(ServiceWorkerFetchDispatcher::FetchEventResult::kGotResponse,
            result);
  EXPECT_EQ(response1->status_code, response2->status_code);
  EXPECT_EQ(response1->status_text, response2->status_text);
  EXPECT_EQ(response1->response_time, response2->response_time);
  EXPECT_EQ("cache_name", *response2->cache_storage_cache_name);
  EXPECT_EQ(network::mojom::FetchResponseSource::kCacheStorage,
            response2->response_source);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       FetchEvent_respondWithRejection) {
  StartServerAndNavigateToSetup();
  ServiceWorkerFetchDispatcher::FetchEventResult result;
  blink::mojom::FetchAPIResponsePtr response;
  ASSERT_EQ(Install("/service_worker/fetch_event_rejected.js"),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(Activate(), blink::ServiceWorkerStatusCode::kOk);

  ConsoleListener console_listener;
  version_->embedded_worker()->AddObserver(&console_listener);

  blink::mojom::ServiceWorkerFetchHandlerErrorsPtr errors;
  FetchOnRegisteredWorker("/service_worker/empty.html", &result, &response,
                          &errors);
  const std::u16string expected1 =
      u"resulted in a network error response: the promise was rejected.";
  const std::u16string expected2 =
      u"Uncaught (in promise) Rejecting respondWith promise";
  console_listener.WaitForConsoleMessages(2);
  ASSERT_NE(std::u16string::npos,
            console_listener.messages()[0].find(expected1));
  ASSERT_EQ(0u, console_listener.messages()[1].find(expected2));
  version_->embedded_worker()->RemoveObserver(&console_listener);

  ASSERT_EQ(ServiceWorkerFetchDispatcher::FetchEventResult::kGotResponse,
            result);
  EXPECT_EQ(0, response->status_code);
  EXPECT_TRUE(!errors || (!errors->race_fetch_error_code.has_value() &&
                          !errors->regular_fetch_error_code.has_value()));

  EXPECT_FALSE(response->blob);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       FetchEvent_respondWithFetchError) {
  StartServerAndNavigateToSetup();
  ServiceWorkerFetchDispatcher::FetchEventResult result;
  blink::mojom::FetchAPIResponsePtr response;
  ASSERT_EQ(Install("/service_worker/fetch_event_respond_with_fetch.js"),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(Activate(), blink::ServiceWorkerStatusCode::kOk);

  blink::mojom::ServiceWorkerFetchHandlerErrorsPtr errors;
  FetchOnRegisteredWorker("/close-socket", &result, &response, &errors);

  ASSERT_EQ(ServiceWorkerFetchDispatcher::FetchEventResult::kGotResponse,
            result);
  EXPECT_EQ(0, response->status_code);
  ASSERT_TRUE(errors);
  EXPECT_FALSE(errors->race_fetch_error_code.has_value());
  ASSERT_TRUE(errors->regular_fetch_error_code.has_value());
  EXPECT_NE(0, *errors->regular_fetch_error_code);
}

// Tests that the browser cache is bypassed on update checks after 24 hours
// elapsed since the last update check that accessed network.
//
// Due to the nature of what this is testing, this test depends on the system
// clock being reasonable during the test. So it might break on daylight savings
// leap or something:
// https://groups.google.com/a/chromium.org/d/msg/chromium-dev/C3EvKPrb0XM/4Jv02SpNYncJ
IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       UpdateBypassesCacheAfter24Hours) {
  const char kScope[] = "/service_worker/handle_fetch.html";
  const char kWorkerUrl[] = "/service_worker/update_worker.js";

  // Tell the server to return a new script for each `update_worker.js` request.
  embedded_test_server()->RegisterRequestHandler(
      base::BindRepeating(&RequestHandlerForUpdateWorker));
  StartServerAndNavigateToSetup();

  // Register a service worker.

  // Make options. Set to kAll so updating exercises the browser cache.
  blink::mojom::ServiceWorkerRegistrationOptions options(
      embedded_test_server()->GetURL(kScope),
      blink::mojom::ScriptType::kClassic,
      blink::mojom::ServiceWorkerUpdateViaCache::kAll);
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));

  // Register and wait for activation.
  auto observer = base::MakeRefCounted<WorkerActivatedObserver>(wrapper());
  observer->Init();
  public_context()->RegisterServiceWorker(
      embedded_test_server()->GetURL(kWorkerUrl), key, options,
      GlobalRenderFrameHostId(),
      base::BindOnce(&ExpectRegisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
  observer->Wait();
  int64_t registration_id = observer->registration_id();

  // The registration's last update time should be non-null.
  base::Time last_update_time = GetLastUpdateCheck(registration_id);
  EXPECT_NE(base::Time(), last_update_time);

  // Try to update. The request should hit the browser cache so no update should
  // be found.
  {
    blink::ServiceWorkerStatusCode status =
        blink::ServiceWorkerStatusCode::kErrorFailed;
    bool update_found = true;
    UpdateRegistration(registration_id, &status, &update_found);
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status);
    EXPECT_FALSE(update_found);
  }
  // The last update time should be unchanged.
  EXPECT_EQ(last_update_time, GetLastUpdateCheck(registration_id));

  // Set the last update time far in the past.
  {
    last_update_time = base::Time::Now() - base::Hours(24);
    SetLastUpdateCheck(registration_id, last_update_time);
  }

  // Try to update again. The browser cache should be bypassed so the update
  // should be found.
  {
    blink::ServiceWorkerStatusCode status =
        blink::ServiceWorkerStatusCode::kErrorFailed;
    bool update_found = false;
    UpdateRegistration(registration_id, &status, &update_found);
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status);
    EXPECT_TRUE(update_found);
  }
  // The last update time should be bumped.
  EXPECT_LT(last_update_time, GetLastUpdateCheck(registration_id));

  // Tidy up.
  base::RunLoop run_loop;
  public_context()->UnregisterServiceWorker(
      embedded_test_server()->GetURL(kScope), key,
      base::BindOnce(&ExpectUnregisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk,
                     run_loop.QuitClosure()));
  run_loop.Run();
}

// Regression test for https://crbug.com/1032517.
IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       UpdateWithScriptLargerThanMojoDataPipeBuffer) {
  const char kScope[] = "/service_worker/handle_fetch.html";
  const char kWorkerUrl[] = "/service_worker/update_worker.js";

  // Tell the server to return a new script for each `update_worker.js` request.
  embedded_test_server()->RegisterRequestHandler(
      base::BindRepeating(&RequestHandlerForBigWorkerScript));
  StartServerAndNavigateToSetup();

  // Register a service worker and wait for activation.
  blink::mojom::ServiceWorkerRegistrationOptions options(
      embedded_test_server()->GetURL(kScope),
      blink::mojom::ScriptType::kClassic,
      blink::mojom::ServiceWorkerUpdateViaCache::kNone);
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
  auto observer = base::MakeRefCounted<WorkerActivatedObserver>(wrapper());
  observer->Init();
  public_context()->RegisterServiceWorker(
      embedded_test_server()->GetURL(kWorkerUrl), key, options,
      GlobalRenderFrameHostId(),
      base::BindOnce(&ExpectRegisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
  observer->Wait();
  int64_t registration_id = observer->registration_id();

  // Try to update. Update should have succeeded.
  {
    blink::ServiceWorkerStatusCode status =
        blink::ServiceWorkerStatusCode::kErrorFailed;
    bool update_found = true;
    UpdateRegistration(registration_id, &status, &update_found);
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status);
    EXPECT_TRUE(update_found);
  }

  // Tidy up.
  base::RunLoop run_loop;
  public_context()->UnregisterServiceWorker(
      embedded_test_server()->GetURL(kScope), key,
      base::BindOnce(&ExpectUnregisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk,
                     run_loop.QuitClosure()));
  run_loop.Run();
}

class ServiceWorkerVersionWithScriptTypeBrowserTest
    : public ServiceWorkerVersionBrowserTest,
      public testing::WithParamInterface<blink::mojom::ScriptType> {};

INSTANTIATE_TEST_SUITE_P(
    All,
    ServiceWorkerVersionWithScriptTypeBrowserTest,
    testing::Values(blink::mojom::ScriptType::kClassic,
                    blink::mojom::ScriptType::kModule),
    [](const testing::TestParamInfo<blink::mojom::ScriptType>& info) {
      switch (info.param) {
        case blink::mojom::ScriptType::kClassic:
          return "Classic";
        case blink::mojom::ScriptType::kModule:
          return "Module";
      }
    });

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerVersionWithScriptTypeBrowserTest,
    UpdateMainScriptHeadersWithIdenticalBodyAndChangedImport) {
  const blink::mojom::ScriptType script_type = GetParam();
  static constexpr char kScope[] = "/service_worker/handle_fetch.html";
  static constexpr char kWorkerUrl[] = "/service_worker/update_csp_worker.js";
  static constexpr char kImportUrl[] = "/service_worker/update_csp_import.js";

  embedded_test_server()->RegisterRequestHandler(base::BindLambdaForTesting(
      [script_type, main_request_count = std::make_unique<std::atomic<int>>(0),
       import_request_count = std::make_unique<std::atomic<int>>(0)](
          const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url == kWorkerUrl) {
          const int count = ++(*main_request_count);
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/javascript");
          response->set_content(
              script_type == blink::mojom::ScriptType::kModule
                  ? "import '/service_worker/update_csp_import.js';\n"
                  : "importScripts('/service_worker/update_csp_import.js');\n");
          // Serve 'unsafe-eval' only on the initial registration fetch.
          // Subsequent update fetches tighten the CSP while keeping the main
          // script body byte-for-byte identical.
          response->AddCustomHeader("Content-Security-Policy",
                                    count == 1
                                        ? "script-src 'self' 'unsafe-eval'"
                                        : "script-src 'self'");
          return response;
        }
        if (request.relative_url == kImportUrl) {
          const int count = ++(*import_request_count);
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/javascript");
          response->set_content(base::StringPrintf(
              "self.importedMarker = 'v%d';\n", count == 1 ? 1 : 2));
          return response;
        }
        return nullptr;
      }));
  StartServerAndNavigateToSetup();

  blink::mojom::ServiceWorkerRegistrationOptions options(
      embedded_test_server()->GetURL(kScope), script_type,
      blink::mojom::ServiceWorkerUpdateViaCache::kNone);
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));

  auto initial_observer =
      base::MakeRefCounted<WorkerActivatedObserver>(wrapper());
  initial_observer->Init();
  public_context()->RegisterServiceWorker(
      embedded_test_server()->GetURL(kWorkerUrl), key, options,
      GlobalRenderFrameHostId(),
      base::BindOnce(&ExpectRegisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
  initial_observer->Wait();
  const int64_t registration_id = initial_observer->registration_id();
  const int64_t initial_version_id = initial_observer->version_id();

  auto execute_script = [](ServiceWorkerVersion* target_version,
                           const std::string& script, base::Value* value_out,
                           std::string* error_out) {
    base::RunLoop run_loop;
    target_version->ExecuteScriptForTest(
        script,
        base::BindLambdaForTesting(
            [&](base::Value value, const std::optional<std::string>& err) {
              *value_out = std::move(value);
              *error_out = err.value_or("<no error>");
              run_loop.Quit();
            }));
    run_loop.Run();
  };

  scoped_refptr<ServiceWorkerRegistration> registration =
      wrapper()->context()->GetLiveRegistration(registration_id);
  ASSERT_TRUE(registration);
  scoped_refptr<ServiceWorkerVersion> initial_version =
      registration->active_version();
  ASSERT_TRUE(initial_version);
  EXPECT_EQ(initial_version_id, initial_version->version_id());

  // Verify initial version loaded 'v1' and allows eval() under initial CSP.
  {
    base::Value value;
    std::string error;
    execute_script(initial_version.get(), "self.importedMarker;", &value,
                   &error);
    EXPECT_THAT(value, base::test::IsJson(R"("v1")"));
    EXPECT_EQ("<no error>", error);

    execute_script(initial_version.get(), "eval('40 + 2');", &value, &error);
    EXPECT_THAT(value, base::test::IsJson("42"));
    EXPECT_EQ("<no error>", error);
  }

  // Trigger an update where the main script body is identical, the main script
  // CSP header removes 'unsafe-eval', and the imported script body changes.
  auto update_observer =
      base::MakeRefCounted<WorkerActivatedObserver>(wrapper());
  update_observer->Init();
  {
    blink::ServiceWorkerStatusCode status =
        blink::ServiceWorkerStatusCode::kErrorFailed;
    bool update_found = false;
    UpdateRegistration(registration_id, &status, &update_found);
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status);
    EXPECT_TRUE(update_found);
  }
  update_observer->Wait();

  scoped_refptr<ServiceWorkerVersion> updated_version =
      registration->active_version();
  ASSERT_TRUE(updated_version);
  EXPECT_NE(initial_version_id, updated_version->version_id());

  // Verify the updated worker loaded 'v2' and enforces the updated CSP header.
  {
    base::Value value;
    std::string error;
    execute_script(updated_version.get(), "self.importedMarker;", &value,
                   &error);
    EXPECT_THAT(value, base::test::IsJson(R"("v2")"));
    EXPECT_EQ("<no error>", error);

    execute_script(updated_version.get(), "eval('40 + 2');", &value, &error);
    EXPECT_TRUE(value.is_none());
    EXPECT_NE(std::string::npos, error.find("EvalError")) << error;
  }

  // Stop and restart the updated worker from storage to verify the updated
  // response headers were persisted to disk.
  {
    base::RunLoop stop_loop;
    updated_version->StopWorker(stop_loop.QuitClosure());
    stop_loop.Run();

    base::RunLoop start_loop;
    blink::ServiceWorkerStatusCode start_status =
        blink::ServiceWorkerStatusCode::kErrorFailed;
    updated_version->StartWorker(
        ServiceWorkerMetrics::EventType::UNKNOWN,
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          start_status = status;
          start_loop.Quit();
        }));
    start_loop.Run();
    ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk, start_status);

    base::Value value;
    std::string error;
    execute_script(updated_version.get(), "eval('40 + 2');", &value, &error);
    EXPECT_TRUE(value.is_none());
    EXPECT_NE(std::string::npos, error.find("EvalError")) << error;
  }

  // Tidy up.
  base::RunLoop run_loop;
  public_context()->UnregisterServiceWorker(
      embedded_test_server()->GetURL(kScope), key,
      base::BindOnce(&ExpectUnregisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk,
                     run_loop.QuitClosure()));
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest, FetchWithSaveData) {
  embedded_test_server()->RegisterRequestHandler(
      base::BindRepeating(&VerifySaveDataHeaderInRequest));
  StartServerAndNavigateToSetup();
  MockContentBrowserClient content_browser_client;
  content_browser_client.set_data_saver_enabled(true);
  shell()->web_contents()->OnWebPreferencesChanged();
  EXPECT_EQ(Install("/service_worker/fetch_in_install.js"),
            blink::ServiceWorkerStatusCode::kOk);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       RequestWorkerScriptWithSaveData) {
  embedded_test_server()->RegisterRequestHandler(
      base::BindRepeating(&VerifySaveDataHeaderInRequest));
  StartServerAndNavigateToSetup();
  MockContentBrowserClient content_browser_client;
  content_browser_client.set_data_saver_enabled(true);
  shell()->web_contents()->OnWebPreferencesChanged();
  EXPECT_EQ(Install("/service_worker/generated_sw.js"),
            blink::ServiceWorkerStatusCode::kOk);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest, FetchWithoutSaveData) {
  embedded_test_server()->RegisterRequestHandler(
      base::BindRepeating(&VerifySaveDataHeaderNotInRequest));
  StartServerAndNavigateToSetup();
  MockContentBrowserClient content_browser_client;
  EXPECT_EQ(Install("/service_worker/fetch_in_install.js"),
            blink::ServiceWorkerStatusCode::kOk);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest, RendererCrash) {
  // Start a worker.
  StartServerAndNavigateToSetup();
  SetUpRegistration("/service_worker/worker.js");
  ASSERT_EQ(StartWorker(), blink::ServiceWorkerStatusCode::kOk);

  // Crash the renderer process. The version should stop.
  RenderProcessHost* process =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();
  RenderProcessHostWatcher process_watcher(
      process, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  base::RunLoop run_loop;
  StopObserver observer(run_loop.QuitClosure());
  version_->AddObserver(&observer);
  process->Shutdown(content::RESULT_CODE_KILLED);
  run_loop.Run();
  process_watcher.Wait();

  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
  version_->RemoveObserver(&observer);
}

// Checks if ServiceWorkerVersion has the correct value of COEP when a new
// worker is installed.
IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       CrossOriginEmbedderPolicyValue_Install) {
  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      &RequestHandlerForWorkerScriptWithCoep,
      network::mojom::CrossOriginEmbedderPolicyValue::kRequireCorp));
  StartServerAndNavigateToSetup();

  // The version cannot get the proper COEP value until the worker is started.
  SetUpRegistration("/service_worker/generated");
  EXPECT_FALSE(version_->cross_origin_embedder_policy());

  // Once it's started, the worker script is read from the network and the COEP
  // value is set to the version.
  ASSERT_EQ(StartWorker(), blink::ServiceWorkerStatusCode::kOk);
  EXPECT_THAT(version_->cross_origin_embedder_policy(),
              Pointee(Eq(CrossOriginEmbedderPolicyRequireCorp())));
}

// Tests that JS can be executed in the context of a running service worker.
IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       ExecuteScriptForTesting) {
  StartServerAndNavigateToSetup();
  SetUpRegistration("/service_worker/execute_script_worker.js");
  ASSERT_EQ(StartWorker(), blink::ServiceWorkerStatusCode::kOk);
  ASSERT_TRUE(version_);

  auto execute_script_helper = [this](const std::string& script,
                                      base::Value* value_out,
                                      std::string* error_out) {
    base::RunLoop run_loop;
    auto callback = [&run_loop, value_out, error_out](
                        base::Value value,
                        const std::optional<std::string>& error) {
      *value_out = std::move(value);
      *error_out = error.value_or("<no error>");
      run_loop.Quit();
    };

    version_->ExecuteScriptForTest(script,
                                   base::BindLambdaForTesting(callback));
    run_loop.Run();
  };

  {
    base::Value value;
    std::string error;
    execute_script_helper("self.workerFlag;", &value, &error);
    EXPECT_THAT(value, base::test::IsJson(R"("worker flag")"));
    EXPECT_EQ("<no error>", error);
  }
  {
    base::Value value;
    std::string error;
    // Execute a script that will hit an exception.
    execute_script_helper("foo = bar + baz;", &value, &error);
    EXPECT_TRUE(value.is_none());
    EXPECT_EQ("Uncaught ReferenceError: bar is not defined", error);
  }
  {
    base::Value value;
    std::string error;
    // Execute a script that evaluates to undefined. This converts to an empty
    // base::Value, and should not throw an error.
    execute_script_helper("(function() { })();", &value, &error);
    EXPECT_TRUE(value.is_none());
    EXPECT_EQ("<no error>", error);
  }
}

// In Fuchsia size-optimized builds, the V8 code cache is explicitly disabled
// to save storage space. Therefore, tests verifying full code cache storage
// behavior for service workers are skipped on these builds.
#if !BUILDFLAG(IS_FUCHSIA) || !defined(__OPTIMIZE_SIZE__)
class ServiceWorkerVersionBrowserV8FullCodeCacheTest
    : public ServiceWorkerVersionBrowserTest,
      public ServiceWorkerVersion::Observer {
 public:
  using self = ServiceWorkerVersionBrowserV8FullCodeCacheTest;
  ServiceWorkerVersionBrowserV8FullCodeCacheTest() = default;
  ~ServiceWorkerVersionBrowserV8FullCodeCacheTest() override {
    if (version_)
      version_->RemoveObserver(this);
  }
  void SetUpRegistrationAndListener(const std::string& worker_url) {
    SetUpRegistration(worker_url);
    version_->AddObserver(this);
  }
  void StartWorkerAndWaitUntilCachedMetadataUpdated(
      blink::ServiceWorkerStatusCode status) {
    DCHECK(!cache_updated_closure_);

    base::RunLoop run_loop;
    cache_updated_closure_ = run_loop.QuitClosure();

    // Start a worker.
    ASSERT_EQ(StartWorker(), status);

    // Wait for the metadata to be stored. This run loop should finish when
    // OnCachedMetadataUpdated() is called.
    run_loop.Run();
  }
  size_t metadata_size() { return metadata_size_; }

 protected:
  // ServiceWorkerVersion::Observer overrides
  void OnCachedMetadataUpdated(ServiceWorkerVersion* version,
                               size_t size) override {
    DCHECK(cache_updated_closure_);
    metadata_size_ = size;
    std::move(cache_updated_closure_).Run();
  }

 private:
  base::OnceClosure cache_updated_closure_;
  size_t metadata_size_ = 0;
};

IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserV8FullCodeCacheTest,
                       FullCode) {
  StartServerAndNavigateToSetup();
  SetUpRegistrationAndListener("/service_worker/worker.js");

  StartWorkerAndWaitUntilCachedMetadataUpdated(
      blink::ServiceWorkerStatusCode::kOk);

  // The V8 code cache should be stored to the storage. It must have size
  // greater than 16 bytes.
  EXPECT_GT(static_cast<int>(metadata_size()), kV8CacheTimeStampDataSize);

  // Stop the worker.
  StopWorker();
}
#endif  // !BUILDFLAG(IS_FUCHSIA) || !defined(__OPTIMIZE_SIZE__)

class CacheStorageEagerReadingTest : public ServiceWorkerVersionBrowserTest {
 public:
  void SetupServiceWorkerAndDoFetch(
      const std::string& fetch_url,
      blink::mojom::FetchAPIResponsePtr* response_out) {
    SetupServiceWorkerAndDoFetch(fetch_url, "", response_out);
  }

  void SetupServiceWorkerAndDoFetch(
      const std::string& fetch_url,
      const std::string& range_header,
      blink::mojom::FetchAPIResponsePtr* response_out) {
    StartServerAndNavigateToSetup();
    ASSERT_EQ(Install("/service_worker/cached_fetch_event.js"),
              blink::ServiceWorkerStatusCode::kOk);
    ASSERT_EQ(Activate(), blink::ServiceWorkerStatusCode::kOk);

    ServiceWorkerFetchDispatcher::FetchEventResult result;
    FetchOnRegisteredWorker(fetch_url, range_header, &result, response_out);
  }

  void ExpectNormalCacheResponse(blink::mojom::FetchAPIResponsePtr response) {
    EXPECT_EQ(network::mojom::FetchResponseSource::kCacheStorage,
              response->response_source);

    // A normal cache_storage response should have a blob for the body.
    mojo::Remote<blink::mojom::Blob> blob(std::move(response->blob->blob));

    // The blob should contain the expected body content.
    EXPECT_EQ(storage::BlobToString(blob.get()).length(), 1075u);

    // Since this js response was stored in the install event it should have
    // code cache stored in the cached metadata blob.
    ASSERT_TRUE(response->cached_metadata);
    mojo::Remote<blink::mojom::Blob> cached_metadata(
        std::move(response->cached_metadata->blob));
    EXPECT_GT(storage::BlobToString(cached_metadata.get()).size(),
              static_cast<size_t>(kV8CacheTimeStampDataSize));
  }

  void ExpectEagerlyReadCacheResponse(
      blink::mojom::FetchAPIResponsePtr response) {
    EXPECT_EQ(network::mojom::FetchResponseSource::kCacheStorage,
              response->response_source);

    // An eagerly read cache_storage response should not have a blob.  Instead
    // the body is provided out-of-band in a mojo DataPipe.  The pipe is not
    // surfaced here in this test.
    EXPECT_FALSE(response->blob);

    // An eagerly read response should still have cached_metadata, though.
    // This is provided so that js resources can still load code cache.
    ASSERT_TRUE(response->cached_metadata);
    mojo::Remote<blink::mojom::Blob> cached_metadata(
        std::move(response->cached_metadata->blob));

    // Since this js response was stored in the install event it should have
    // code cache stored in the cached metadata blob.
    EXPECT_GT(storage::BlobToString(cached_metadata.get()).size(),
              static_cast<size_t>(kV8CacheTimeStampDataSize));
  }

  // The service worker script always matches against this URL.
  static constexpr const char* kCacheMatchURL =
      "/service_worker/v8_cache_test.js";

  // A URL that will be different from the cache.match() executed in
  // the service worker fetch handler.
  static constexpr const char* kOtherURL =
      "/service_worker/non-matching-url.js";
};

IN_PROC_BROWSER_TEST_F(CacheStorageEagerReadingTest,
                       CacheMatchInRelatedFetchEvent) {
  blink::mojom::FetchAPIResponsePtr response;
  SetupServiceWorkerAndDoFetch(kCacheMatchURL, &response);
  ExpectEagerlyReadCacheResponse(std::move(response));
}

IN_PROC_BROWSER_TEST_F(CacheStorageEagerReadingTest,
                       CacheMatchInUnrelatedFetchEvent) {
  blink::mojom::FetchAPIResponsePtr response;
  SetupServiceWorkerAndDoFetch(kOtherURL, &response);
  ExpectNormalCacheResponse(std::move(response));
}

IN_PROC_BROWSER_TEST_F(CacheStorageEagerReadingTest,
                       CacheMatchInRelatedFetchEventWithRangeRequest) {
  blink::mojom::FetchAPIResponsePtr response;
  SetupServiceWorkerAndDoFetch(kCacheMatchURL, "bytes=0-8", &response);
  EXPECT_TRUE(response);
  ExpectNormalCacheResponse(std::move(response));
}

namespace {

class TestCookieChangeListener : public network::mojom::CookieChangeListener {
 public:
  TestCookieChangeListener() = default;
  ~TestCookieChangeListener() override = default;

  mojo::PendingRemote<network::mojom::CookieChangeListener>
  BindNewPipeAndPassRemote() {
    mojo::PendingRemote<network::mojom::CookieChangeListener> remote =
        receiver_.BindNewPipeAndPassRemote();
    // Observe peer disconnection when the RestrictedCookieManager tears down
    // its registered change listeners.
    receiver_.set_disconnect_handler(base::BindOnce(
        &TestCookieChangeListener::OnDisconnect, base::Unretained(this)));
    return remote;
  }

  void OnCookieChange(const net::CookieChangeInfo& change) override {
    changes_.push_back(change);
    if (change_quit_closure_) {
      std::move(change_quit_closure_).Run();
    }
  }

  void WaitForChange() {
    if (!changes_.empty()) {
      return;
    }
    base::RunLoop run_loop;
    change_quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void WaitForDisconnect() {
    if (disconnected_) {
      return;
    }
    base::RunLoop run_loop;
    disconnect_quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  bool disconnected() const { return disconnected_; }
  const std::vector<net::CookieChangeInfo>& changes() const { return changes_; }

 private:
  void OnDisconnect() {
    disconnected_ = true;
    receiver_.reset();
    if (disconnect_quit_closure_) {
      std::move(disconnect_quit_closure_).Run();
    }
  }

  std::vector<net::CookieChangeInfo> changes_;
  bool disconnected_ = false;
  base::OnceClosure change_quit_closure_;
  base::OnceClosure disconnect_quit_closure_;
  mojo::Receiver<network::mojom::CookieChangeListener> receiver_{this};
};

class HoldingRestrictedCookieManagerContentBrowserClient
    : public ContentBrowserTestContentBrowserClient {
 public:
  ~HoldingRestrictedCookieManagerContentBrowserClient() override = default;

  bool WillCreateRestrictedCookieManager(
      network::mojom::RestrictedCookieManagerRole role,
      BrowserContext* browser_context,
      const url::Origin& origin,
      const net::IsolationInfo& isolation_info,
      bool is_service_worker,
      int process_id,
      int routing_id,
      bool prefer_bound_cookie_context,
      mojo::PendingReceiver<network::mojom::RestrictedCookieManager>* receiver)
      override {
    if (!is_service_worker) {
      return false;
    }
    held_receiver_ = std::move(*receiver);
    if (bind_quit_closure_) {
      std::move(bind_quit_closure_).Run();
    }
    return true;
  }

  void WaitForBind() {
    if (held_receiver_.is_valid()) {
      return;
    }
    base::RunLoop run_loop;
    bind_quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void ResetHeldReceiver() { held_receiver_.reset(); }

  mojo::PendingReceiver<network::mojom::RestrictedCookieManager>
  TakeHeldReceiver() {
    return std::move(held_receiver_);
  }

 private:
  mojo::PendingReceiver<network::mojom::RestrictedCookieManager> held_receiver_;
  base::OnceClosure bind_quit_closure_;
};

net::CookieList GetBrowserCookiesSync(StoragePartition* partition,
                                      const GURL& url) {
  net::CookieOptions options = net::CookieOptions::MakeAllInclusive();
  base::test::TestFuture<const net::CookieAccessResultList&,
                         const net::CookieAccessResultList&>
      future;
  partition->GetCookieManagerForBrowserProcess()->GetCookieList(
      url, options, net::CookiePartitionKeyCollection(), future.GetCallback());
  return net::cookie_util::StripAccessResults(std::get<0>(future.Take()));
}

}  // namespace

// Verifies that RestrictedCookieManager and CookieChangeListener pipes bound
// through a service worker's BrowserInterfaceBroker work while its
// ServiceWorkerHost is alive, are closed when the host is destroyed while the
// renderer process stays alive, and can be bound freshly on restart.
IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       RestrictedCookieManagerClosedOnHostDestruction) {
  StartServerAndNavigateToSetup();
  SetUpRegistration("/service_worker/worker.js");

  BrowserContext* browser_context =
      shell()->web_contents()->GetBrowserContext();
  const GURL scope_url = embedded_test_server()->GetURL("/service_worker/");
  const url::Origin origin = url::Origin::Create(scope_url);
  const net::SiteForCookies site_for_cookies =
      net::SiteForCookies::FromOrigin(origin);
  RenderProcessHost* worker_process =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();
  ASSERT_NE(nullptr, worker_process);
  const ChildProcessId process_id = worker_process->GetID();

  ASSERT_TRUE(SetCookie(browser_context, scope_url, "initial_cookie=1"));

  auto provider_info =
      blink::mojom::ServiceWorkerProviderInfoForStartWorker::New();
  auto host = std::make_unique<ServiceWorkerHost>(
      provider_info->host_remote.InitWithNewEndpointAndPassReceiver(),
      *version_, wrapper()->context()->AsWeakPtr());
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker_remote;
  mojo::PendingReceiver<service_manager::mojom::InterfaceProvider>
      pending_interface_provider;
  host->CompleteStartWorkerPreparation(
      process_id, broker_remote.BindNewPipeAndPassReceiver(),
      pending_interface_provider.InitWithNewPipeAndPassRemote());

  mojo::Remote<network::mojom::RestrictedCookieManager> cookie_manager;
  broker_remote->GetInterface(cookie_manager.BindNewPipeAndPassReceiver());

  // 1. Verify cookie reads, writes, and change notifications succeed while the
  // ServiceWorkerHost is alive.
  {
    auto options = network::mojom::CookieManagerGetOptions::New();
    options->name = "initial_cookie";
    options->match_type = network::mojom::CookieMatchType::EQUALS;
    base::test::TestFuture<const std::vector<net::CookieWithAccessResult>&>
        get_future;
    cookie_manager->GetAllForUrl(
        scope_url, site_for_cookies, origin, net::StorageAccessApiStatus::kNone,
        std::move(options), /*is_ad_tagged=*/false,
        /*apply_devtools_overrides=*/false,
        /*force_disable_third_party_cookies=*/false, get_future.GetCallback());
    const auto& read_cookies = get_future.Get();
    ASSERT_EQ(1u, read_cookies.size());
    EXPECT_EQ("initial_cookie", read_cookies[0].cookie.Name());
    EXPECT_EQ("1", read_cookies[0].cookie.Value());

    base::test::TestFuture<bool> enabled_future;
    cookie_manager->CookiesEnabledFor(
        scope_url, site_for_cookies, origin, net::StorageAccessApiStatus::kNone,
        /*apply_devtools_overrides=*/false, enabled_future.GetCallback());
    EXPECT_TRUE(enabled_future.Get());

    base::test::TestFuture<uint64_t, base::ReadOnlySharedMemoryRegion,
                           const std::string&>
        cookie_string_future;
    cookie_manager->GetCookiesString(
        scope_url, site_for_cookies, origin, net::StorageAccessApiStatus::kNone,
        /*get_version_shared_memory=*/false, /*is_ad_tagged=*/false,
        /*apply_devtools_overrides=*/false,
        /*force_disable_third_party_cookies=*/false,
        cookie_string_future.GetCallback());
    EXPECT_EQ("initial_cookie=1", std::get<2>(cookie_string_future.Take()));
  }

  cookie_manager->SetCookieFromString(
      scope_url, site_for_cookies, origin, net::StorageAccessApiStatus::kNone,
      /*is_ad_tagged=*/false, /*apply_devtools_overrides=*/false,
      "active_worker_cookie=2");
  // Ensure the forwarded SetCookieFromString IPC reaches the network service
  // before querying CookieManager on a separate Mojo pipe.
  base::test::TestFuture<bool> sync_future;
  cookie_manager->CookiesEnabledFor(
      scope_url, site_for_cookies, origin, net::StorageAccessApiStatus::kNone,
      /*apply_devtools_overrides=*/false, sync_future.GetCallback());
  ASSERT_TRUE(sync_future.Get());
  EXPECT_NE(
      std::string::npos,
      GetCookies(browser_context, scope_url).find("active_worker_cookie=2"));

  TestCookieChangeListener change_listener;
  {
    base::test::TestFuture<void> add_listener_future;
    cookie_manager->AddChangeListener(
        scope_url, site_for_cookies, origin, net::StorageAccessApiStatus::kNone,
        change_listener.BindNewPipeAndPassRemote(),
        add_listener_future.GetCallback());
    ASSERT_TRUE(add_listener_future.Wait());
  }
  ASSERT_TRUE(SetCookie(browser_context, scope_url, "observed_cookie=3"));
  change_listener.WaitForChange();
  ASSERT_EQ(1u, change_listener.changes().size());
  EXPECT_EQ("observed_cookie", change_listener.changes()[0].cookie.Name());

  // 2. Destroying ServiceWorkerHost (as happens on worker stop) while the
  // renderer process stays alive must close the RestrictedCookieManager pipe
  // and tear down registered change listeners.
  host.reset();
  ASSERT_TRUE(worker_process->IsInitializedAndNotDead());
  broker_remote.FlushForTesting();
  EXPECT_FALSE(broker_remote.is_connected());

  cookie_manager.FlushForTesting();
  EXPECT_FALSE(cookie_manager.is_connected());
  if (!cookie_manager.is_connected()) {
    change_listener.WaitForDisconnect();
  }

  cookie_manager->SetCookieFromString(
      scope_url, site_for_cookies, origin, net::StorageAccessApiStatus::kNone,
      /*is_ad_tagged=*/false, /*apply_devtools_overrides=*/false,
      "after_stop_cookie=4");
  cookie_manager.FlushForTesting();
  ASSERT_TRUE(SetCookie(browser_context, scope_url, "final_cookie=5"));

  EXPECT_TRUE(change_listener.disconnected());
  EXPECT_EQ(1u, change_listener.changes().size());
  const std::string cookies_after_stop = GetCookies(browser_context, scope_url);
  EXPECT_EQ(std::string::npos, cookies_after_stop.find("after_stop_cookie=4"));
  EXPECT_NE(std::string::npos, cookies_after_stop.find("final_cookie=5"));

  // 3. Verify a newly created ServiceWorkerHost (simulating worker restart) can
  // bind a fresh RestrictedCookieManager and read updated cookies.
  auto restarted_provider_info =
      blink::mojom::ServiceWorkerProviderInfoForStartWorker::New();
  auto restarted_host = std::make_unique<ServiceWorkerHost>(
      restarted_provider_info->host_remote.InitWithNewEndpointAndPassReceiver(),
      *version_, wrapper()->context()->AsWeakPtr());
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> restarted_broker;
  mojo::PendingReceiver<service_manager::mojom::InterfaceProvider>
      restarted_interface_provider;
  restarted_host->CompleteStartWorkerPreparation(
      process_id, restarted_broker.BindNewPipeAndPassReceiver(),
      restarted_interface_provider.InitWithNewPipeAndPassRemote());

  mojo::Remote<network::mojom::RestrictedCookieManager>
      restarted_cookie_manager;
  restarted_broker->GetInterface(
      restarted_cookie_manager.BindNewPipeAndPassReceiver());

  auto options = network::mojom::CookieManagerGetOptions::New();
  options->name = "final_cookie";
  options->match_type = network::mojom::CookieMatchType::EQUALS;
  base::test::TestFuture<const std::vector<net::CookieWithAccessResult>&>
      restarted_get_future;
  restarted_cookie_manager->GetAllForUrl(
      scope_url, site_for_cookies, origin, net::StorageAccessApiStatus::kNone,
      std::move(options), /*is_ad_tagged=*/false,
      /*apply_devtools_overrides=*/false,
      /*force_disable_third_party_cookies=*/false,
      restarted_get_future.GetCallback());
  const auto& restarted_cookies = restarted_get_future.Get();
  ASSERT_EQ(1u, restarted_cookies.size());
  EXPECT_EQ("final_cookie", restarted_cookies[0].cookie.Name());
  EXPECT_EQ("5", restarted_cookies[0].cookie.Value());
}

// Verifies clean disconnection without responder assertions when either the
// backend RestrictedCookieManager disconnects or ServiceWorkerHost is destroyed
// while a request is in flight.
IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       RestrictedCookieManagerClosedOnBackendDisconnect) {
  StartServerAndNavigateToSetup();
  SetUpRegistration("/service_worker/worker.js");

  const GURL scope_url = embedded_test_server()->GetURL("/service_worker/");
  const url::Origin origin = url::Origin::Create(scope_url);
  const net::SiteForCookies site_for_cookies =
      net::SiteForCookies::FromOrigin(origin);
  const ChildProcessId process_id =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID();

  HoldingRestrictedCookieManagerContentBrowserClient browser_client;

  auto provider_info =
      blink::mojom::ServiceWorkerProviderInfoForStartWorker::New();
  auto host = std::make_unique<ServiceWorkerHost>(
      provider_info->host_remote.InitWithNewEndpointAndPassReceiver(),
      *version_, wrapper()->context()->AsWeakPtr());
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker_remote;
  mojo::PendingReceiver<service_manager::mojom::InterfaceProvider>
      pending_interface_provider;
  host->CompleteStartWorkerPreparation(
      process_id, broker_remote.BindNewPipeAndPassReceiver(),
      pending_interface_provider.InitWithNewPipeAndPassRemote());

  // Case 1: Backend disconnects while a request is in flight.
  {
    mojo::Remote<network::mojom::RestrictedCookieManager> cookie_manager;
    broker_remote->GetInterface(cookie_manager.BindNewPipeAndPassReceiver());
    base::RunLoop disconnect_loop;
    cookie_manager.set_disconnect_handler(disconnect_loop.QuitClosure());
    browser_client.WaitForBind();

    auto options = network::mojom::CookieManagerGetOptions::New();
    options->name = "sample_cookie";
    options->match_type = network::mojom::CookieMatchType::EQUALS;

    bool callback_invoked = false;
    cookie_manager->GetAllForUrl(
        scope_url, site_for_cookies, origin, net::StorageAccessApiStatus::kNone,
        std::move(options), /*is_ad_tagged=*/false,
        /*apply_devtools_overrides=*/false,
        /*force_disable_third_party_cookies=*/false,
        base::BindLambdaForTesting(
            [&](const std::vector<net::CookieWithAccessResult>& cookies) {
              callback_invoked = true;
            }));
    base::RunLoop flush_loop;
    cookie_manager.FlushAsyncForTesting(flush_loop.QuitClosure());
    flush_loop.Run();

    browser_client.ResetHeldReceiver();
    disconnect_loop.Run();

    EXPECT_FALSE(callback_invoked);
    EXPECT_FALSE(cookie_manager.is_connected());
  }

  // Case 2: ServiceWorkerHost is destroyed while a request is in flight.
  {
    mojo::Remote<network::mojom::RestrictedCookieManager> cookie_manager;
    broker_remote->GetInterface(cookie_manager.BindNewPipeAndPassReceiver());
    base::RunLoop disconnect_loop;
    cookie_manager.set_disconnect_handler(disconnect_loop.QuitClosure());
    browser_client.WaitForBind();

    auto options = network::mojom::CookieManagerGetOptions::New();
    options->name = "sample_cookie";
    options->match_type = network::mojom::CookieMatchType::EQUALS;

    cookie_manager->GetAllForUrl(
        scope_url, site_for_cookies, origin, net::StorageAccessApiStatus::kNone,
        std::move(options), /*is_ad_tagged=*/false,
        /*apply_devtools_overrides=*/false,
        /*force_disable_third_party_cookies=*/false, base::DoNothing());
    base::RunLoop flush_loop;
    cookie_manager.FlushAsyncForTesting(flush_loop.QuitClosure());
    flush_loop.Run();

    host.reset();
    disconnect_loop.Run();
    EXPECT_FALSE(cookie_manager.is_connected());
  }
}

// Verifies that the JavaScript CookieStore API inside a running service worker
// continues to read and write cookies normally through the worker's broker.
IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       CookieStoreApiWorksInRunningServiceWorker) {
  embedded_test_server()->RegisterRequestHandler(base::BindLambdaForTesting(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/service_worker/cookie_store_sw.js") {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/javascript");
        response->set_content(R"(
          self.addEventListener('install', event => {
            event.waitUntil((async () => {
              await cookieStore.set('sw_js_cookie', 'active_value');
              const item = await cookieStore.get('sw_js_cookie');
              if (!item || item.value !== 'active_value') {
                throw new Error('Unexpected cookie value');
              }
            })());
          });
        )");
        return response;
      }));

  StartServerAndNavigateToSetup();
  EXPECT_EQ(Install("/service_worker/cookie_store_sw.js"),
            blink::ServiceWorkerStatusCode::kOk);

  StoragePartition* partition = shell()
                                    ->web_contents()
                                    ->GetBrowserContext()
                                    ->GetDefaultStoragePartition();
  const GURL worker_url = embedded_test_server()->GetURL("/service_worker/");
  net::CookieList cookies = GetBrowserCookiesSync(partition, worker_url);
  ASSERT_EQ(1u, cookies.size());
  EXPECT_EQ("sw_js_cookie", cookies[0].Name());
  EXPECT_EQ("active_value", cookies[0].Value());

  // Start the installed worker, bind RestrictedCookieManager on its live
  // ServiceWorkerHost, and verify StopWorker() tears down the pipe while the
  // renderer process stays alive.
  ASSERT_EQ(StartWorker(), blink::ServiceWorkerStatusCode::kOk);
  ASSERT_NE(nullptr, version_->worker_host());
  base::WeakPtr<ServiceWorkerHost> worker_host_weak =
      version_->worker_host()->GetWeakPtr();
  RenderProcessHost* worker_process = version_->worker_host()->GetProcessHost();
  ASSERT_NE(nullptr, worker_process);

  mojo::Remote<network::mojom::RestrictedCookieManager> rcm_remote;
  version_->worker_host()->BindRestrictedCookieManager(
      rcm_remote.BindNewPipeAndPassReceiver());

  StopWorker();
  ASSERT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
  EXPECT_FALSE(worker_host_weak);
  EXPECT_TRUE(worker_process->IsInitializedAndNotDead());

  rcm_remote.FlushForTesting();
  EXPECT_FALSE(rcm_remote.is_connected());
}

class ServiceWorkerRestrictedCookieManagerBrowserTest
    : public ServiceWorkerVersionBrowserTest {
 public:
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ServiceWorkerVersionBrowserTest::SetUpOnMainThread();
  }
};

// Verifies that ServiceWorkerHost's RestrictedCookieManager allows empty-URL
// AddChangeListener no-ops, while rejecting cross-origin URLs and mismatched
// cookie domains with bad Mojo messages on the worker receiver.
IN_PROC_BROWSER_TEST_F(ServiceWorkerRestrictedCookieManagerBrowserTest,
                       RestrictedCookieManagerRejectsInvalidRequests) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
  https_server.AddDefaultHandlers(GetTestDataFilePath());
  ASSERT_TRUE(https_server.Start());

  NavigateToURLBlockUntilNavigationsComplete(
      shell(), https_server.GetURL("a.test", "/service_worker/empty.html"), 1);

  const GURL worker_url = https_server.GetURL("a.test", "/service_worker/");
  const url::Origin worker_origin = url::Origin::Create(worker_url);
  const net::SiteForCookies site_for_cookies =
      net::SiteForCookies::FromUrl(worker_url);
  const ChildProcessId process_id =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID();

  blink::mojom::ServiceWorkerRegistrationOptions options;
  options.scope = worker_url;
  registration_ = CreateNewServiceWorkerRegistration(
      wrapper()->context()->registry(), options,
      blink::StorageKey::CreateFirstParty(worker_origin));
  registration_->set_last_update_check(base::Time::Now());
  version_ = CreateNewServiceWorkerVersion(
      wrapper()->context()->registry(), registration_.get(),
      https_server.GetURL("a.test", "/service_worker/worker.js"),
      blink::mojom::ScriptType::kClassic);
  wrapper()->context()->registry().NotifyInstallingRegistration(
      registration_.get());

  auto provider_info =
      blink::mojom::ServiceWorkerProviderInfoForStartWorker::New();
  auto host = std::make_unique<ServiceWorkerHost>(
      provider_info->host_remote.InitWithNewEndpointAndPassReceiver(),
      *version_, wrapper()->context()->AsWeakPtr());
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker_remote;
  mojo::PendingReceiver<service_manager::mojom::InterfaceProvider>
      pending_interface_provider;
  host->CompleteStartWorkerPreparation(
      process_id, broker_remote.BindNewPipeAndPassReceiver(),
      pending_interface_provider.InitWithNewPipeAndPassRemote());

  // 1. Empty URL on AddChangeListener returns cleanly without a bad message.
  {
    mojo::Remote<network::mojom::RestrictedCookieManager> rcm_remote;
    broker_remote->GetInterface(rcm_remote.BindNewPipeAndPassReceiver());
    TestCookieChangeListener listener;
    base::test::TestFuture<void> add_future;
    rcm_remote->AddChangeListener(GURL(), site_for_cookies, worker_origin,
                                  net::StorageAccessApiStatus::kNone,
                                  listener.BindNewPipeAndPassRemote(),
                                  add_future.GetCallback());
    ASSERT_TRUE(add_future.Wait());
    EXPECT_TRUE(rcm_remote.is_connected());
  }

  // 2. Cross-origin URL on GetAllForUrl reports a bad message and disconnects.
  {
    mojo::test::BadMessageObserver bad_message_observer;
    mojo::Remote<network::mojom::RestrictedCookieManager> rcm_remote;
    broker_remote->GetInterface(rcm_remote.BindNewPipeAndPassReceiver());

    auto match_options = network::mojom::CookieManagerGetOptions::New();
    match_options->name = "";
    match_options->match_type = network::mojom::CookieMatchType::STARTS_WITH;
    rcm_remote->GetAllForUrl(
        GURL("https://other.example/service_worker/"), site_for_cookies,
        worker_origin, net::StorageAccessApiStatus::kNone,
        std::move(match_options), /*is_ad_tagged=*/false,
        /*apply_devtools_overrides=*/false,
        /*force_disable_third_party_cookies=*/false, base::DoNothing());
    EXPECT_EQ("Incorrect url origin", bad_message_observer.WaitForBadMessage());
    rcm_remote.FlushForTesting();
    EXPECT_FALSE(rcm_remote.is_connected());
  }

  // 3. Mismatched domain on SetCanonicalCookie reports a bad message and
  // disconnects without forwarding to NetworkService.
  {
    mojo::test::BadMessageObserver bad_message_observer;
    mojo::Remote<network::mojom::RestrictedCookieManager> rcm_remote;
    broker_remote->GetInterface(rcm_remote.BindNewPipeAndPassReceiver());

    auto cookie_params = network::mojom::RestrictedCanonicalCookieParams::New();
    cookie_params->name = "mismatch_cookie";
    cookie_params->value = "val";
    cookie_params->domain = "other.example";
    cookie_params->path = "/";
    cookie_params->secure = true;
    cookie_params->same_site = net::CookieSameSite::LAX_MODE;
    cookie_params->priority = net::COOKIE_PRIORITY_MEDIUM;
    cookie_params->partitioned =
        network::mojom::RestrictedCookiePartition::UNPARTITIONED;

    rcm_remote->SetCanonicalCookie(
        std::move(cookie_params), worker_url, site_for_cookies, worker_origin,
        net::StorageAccessApiStatus::kNone, /*is_ad_tagged=*/false,
        /*apply_devtools_overrides=*/false, base::DoNothing());
    EXPECT_EQ("Setting cookies on other domains is disallowed.",
              bad_message_observer.WaitForBadMessage());
    rcm_remote.FlushForTesting();
    EXPECT_FALSE(rcm_remote.is_connected());
  }
}

namespace {

// Proxies URLLoaderFactory requests while setting kURLLoadOptionUseHeaderClient
// and implementing TrustedURLLoaderHeaderClient + TrustedHeaderClient, matching
// production header-client consumers (such as extensions WebRequest).
class ProxyingHeaderClientBrowserClient
    : public ContentBrowserTestContentBrowserClient,
      public network::mojom::TrustedURLLoaderHeaderClient,
      public network::mojom::TrustedHeaderClient {
 public:
  ProxyingHeaderClientBrowserClient() = default;
  ~ProxyingHeaderClientBrowserClient() override = default;

  bool saw_browser_initiated_sw_script_factory() const {
    return saw_browser_initiated_sw_script_factory_;
  }
  bool saw_factory_override_and_secure_dns_ptrs() const {
    return saw_factory_override_and_secure_dns_ptrs_;
  }
  size_t headers_received_count() const { return headers_received_count_; }

  void ResetObservedFactoryFlags() {
    saw_browser_initiated_sw_script_factory_ = false;
    saw_factory_override_and_secure_dns_ptrs_ = false;
  }

  // ContentBrowserClient:
  void WillCreateURLLoaderFactory(
      BrowserContext* browser_context,
      RenderFrameHost* frame,
      int render_process_id,
      URLLoaderFactoryType type,
      const url::Origin& request_initiator,
      const net::IsolationInfo& isolation_info,
      std::optional<int64_t> navigation_id,
      ukm::SourceIdObj ukm_source_id,
      network::URLLoaderFactoryBuilder& factory_builder,
      mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>*
          header_client,
      bool* bypass_redirect_checks,
      bool* disable_secure_dns,
      network::mojom::URLLoaderFactoryOverridePtr* factory_override,
      scoped_refptr<base::SequencedTaskRunner> navigation_response_task_runner,
      bool is_for_network_service) override {
    ContentBrowserTestContentBrowserClient::WillCreateURLLoaderFactory(
        browser_context, frame, render_process_id, type, request_initiator,
        isolation_info, std::move(navigation_id), ukm_source_id,
        factory_builder, header_client, bypass_redirect_checks,
        disable_secure_dns, factory_override,
        std::move(navigation_response_task_runner), is_for_network_service);
    if (type != URLLoaderFactoryType::kServiceWorkerScript || !header_client ||
        header_client->is_valid()) {
      return;
    }
    if (render_process_id == ChildProcessHost::kInvalidUniqueID) {
      saw_browser_initiated_sw_script_factory_ = true;
      saw_factory_override_and_secure_dns_ptrs_ =
          (factory_override != nullptr && disable_secure_dns != nullptr);
    }
    url_loader_header_client_receivers_.Add(
        this, header_client->InitWithNewPipeAndPassReceiver());
    auto [receiver, target_remote] = factory_builder.Append();
    proxy_factories_.push_back(std::make_unique<HeaderClientOptionProxyFactory>(
        std::move(receiver), std::move(target_remote)));
  }

  // network::mojom::TrustedURLLoaderHeaderClient:
  void OnLoaderCreated(
      int32_t request_id,
      mojo::PendingReceiver<network::mojom::TrustedHeaderClient> receiver)
      override {
    header_client_receivers_.Add(this, std::move(receiver));
  }
  void OnLoaderForCorsPreflightCreated(
      const network::ResourceRequest& request,
      mojo::PendingReceiver<network::mojom::TrustedHeaderClient> receiver)
      override {
    header_client_receivers_.Add(this, std::move(receiver));
  }
  void OnLoaderFailedWithRemoteEndpoint(
      int32_t request_id,
      const net::IPEndPoint& remote_endpoint) override {}

  // network::mojom::TrustedHeaderClient:
  void OnBeforeSendHeaders(const GURL& request_url,
                           const net::HttpRequestHeaders& headers,
                           OnBeforeSendHeadersCallback callback) override {
    std::move(callback).Run(net::OK, std::nullopt, std::nullopt);
  }
  void OnHeadersReceived(const std::string& headers,
                         const net::IPEndPoint& remote_endpoint,
                         const std::optional<net::SSLInfo>& ssl_info,
                         OnHeadersReceivedCallback callback) override {
    ++headers_received_count_;
    std::move(callback).Run(net::OK, std::nullopt, std::nullopt);
  }

 private:
  class HeaderClientOptionProxyFactory final
      : public network::mojom::URLLoaderFactory {
   public:
    HeaderClientOptionProxyFactory(
        mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
        mojo::PendingRemote<network::mojom::URLLoaderFactory> target_factory)
        : target_factory_(std::move(target_factory)) {
      receivers_.Add(this, std::move(receiver));
    }
    ~HeaderClientOptionProxyFactory() override = default;

    void CreateLoaderAndStart(
        mojo::PendingReceiver<network::mojom::URLLoader> receiver,
        int32_t request_id,
        uint32_t options,
        const network::ResourceRequest& url_request,
        mojo::PendingRemote<network::mojom::URLLoaderClient> client,
        const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
        override {
      target_factory_->CreateLoaderAndStart(
          std::move(receiver), request_id,
          options | network::mojom::kURLLoadOptionUseHeaderClient, url_request,
          std::move(client), traffic_annotation);
    }

    void Clone(mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver)
        override {
      receivers_.Add(this, std::move(receiver));
    }

   private:
    mojo::ReceiverSet<network::mojom::URLLoaderFactory> receivers_;
    mojo::Remote<network::mojom::URLLoaderFactory> target_factory_;
  };

  bool saw_browser_initiated_sw_script_factory_ = false;
  bool saw_factory_override_and_secure_dns_ptrs_ = false;
  size_t headers_received_count_ = 0;
  std::vector<std::unique_ptr<HeaderClientOptionProxyFactory>> proxy_factories_;
  mojo::ReceiverSet<network::mojom::TrustedURLLoaderHeaderClient>
      url_loader_header_client_receivers_;
  mojo::ReceiverSet<network::mojom::TrustedHeaderClient>
      header_client_receivers_;
};

}  // namespace

// Verifies that service worker update checks enforce Opaque Response Blocking
// (ORB) in the network service on cross-site imported scripts, both with and
// without a TrustedURLLoaderHeaderClient, while continuing to allow valid
// cross-site JavaScript updates.
class ServiceWorkerUpdateCheckOrbBrowserTest
    : public ServiceWorkerVersionBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  ServiceWorkerUpdateCheckOrbBrowserTest() = default;
  ~ServiceWorkerUpdateCheckOrbBrowserTest() override = default;

  bool UseHeaderClient() const { return GetParam(); }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ServiceWorkerVersionBrowserTest::SetUpCommandLine(command_line);
    IsolateAllSitesForTesting(command_line);
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ServiceWorkerVersionBrowserTest::SetUpOnMainThread();
    https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &ServiceWorkerUpdateCheckOrbBrowserTest::HandleRequest,
        base::Unretained(this)));
    ASSERT_TRUE(https_server_.Start());

    ASSERT_FALSE(net::registry_controlled_domains::SameDomainOrHost(
        https_server_.GetURL("a.test", "/"),
        https_server_.GetURL("b.test", "/"),
        net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES));
  }

 protected:
  void SetImportedScriptResponseAndResetCount(std::string content_type,
                                              std::string body) {
    base::AutoLock auto_lock(lock_);
    imported_content_type_ = std::move(content_type);
    imported_body_ = std::move(body);
    imported_request_count_ = 0;
  }

  int GetImportedRequestCount() {
    base::AutoLock auto_lock(lock_);
    return imported_request_count_;
  }

  scoped_refptr<ServiceWorkerRegistration> FindReadyRegistration(
      const GURL& scope) {
    base::test::TestFuture<blink::ServiceWorkerStatusCode,
                           scoped_refptr<ServiceWorkerRegistration>>
        future;
    wrapper()->FindReadyRegistrationForScope(
        scope, blink::StorageKey::CreateFirstParty(url::Origin::Create(scope)),
        future.GetCallback());
    auto [status, registration] = future.Take();
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status);
    return registration;
  }

 private:
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    const GURL url = request.GetURL();
    if (url.path() == "/page.html") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content("<!DOCTYPE html><title>test</title>");
      return response;
    }
    if (url.path() == "/sw.js") {
      const GURL cross_site_script_url =
          https_server_.GetURL("b.test", "/imported.js");
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/javascript");
      response->AddCustomHeader("Cache-Control", "no-store");
      response->set_content(base::StringPrintf(
          R"(
            self.importedState = 'initial';
            try {
              importScripts('%s');
            } catch (e) {
              self.importedState = 'error:' + e.name;
            }
            self.addEventListener('install', () => self.skipWaiting());
            self.addEventListener('activate', event => {
              event.waitUntil(self.clients.claim());
            });
            self.addEventListener('message', event => {
              event.ports[0].postMessage(self.importedState);
            });
          )",
          cross_site_script_url.spec().c_str()));
      return response;
    }
    if (url.path() == "/imported.js") {
      base::AutoLock auto_lock(lock_);
      ++imported_request_count_;
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type(imported_content_type_);
      response->AddCustomHeader("Cache-Control", "no-store");
      response->set_content(imported_body_);
      return response;
    }
    return nullptr;
  }

  // Declared before `https_server_` so shared state outlives the server's IO
  // thread during teardown.
  base::Lock lock_;
  std::string imported_content_type_ GUARDED_BY(lock_) = "text/javascript";
  std::string imported_body_ GUARDED_BY(lock_) = "self.importedState = 'v1';\n";
  int imported_request_count_ GUARDED_BY(lock_) = 0;

 protected:
  net::EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
};

IN_PROC_BROWSER_TEST_P(ServiceWorkerUpdateCheckOrbBrowserTest,
                       CrossSiteImportedScriptOrbOnUpdate) {
  std::optional<ProxyingHeaderClientBrowserClient> header_browser_client;
  if (UseHeaderClient()) {
    header_browser_client.emplace();
  }

  const GURL page_url = https_server_.GetURL("a.test", "/page.html");
  const GURL scope_url = https_server_.GetURL("a.test", "/");
  const GURL cross_site_import_url =
      https_server_.GetURL("b.test", "/imported.js");
  ASSERT_TRUE(NavigateToURL(shell(), page_url));

  // 1. Register a service worker that imports a valid cross-site script.
  SetImportedScriptResponseAndResetCount("text/javascript",
                                         "self.importedState = 'v1';\n");
  auto initial_activated =
      base::MakeRefCounted<WorkerActivatedObserver>(wrapper());
  initial_activated->Init();
  ASSERT_EQ("DONE", EvalJs(shell(), R"(
    (async () => {
      await navigator.serviceWorker.register('/sw.js', {scope: '/'});
      await navigator.serviceWorker.ready;
      return 'DONE';
    })();
  )"));
  initial_activated->Wait();
  EXPECT_EQ(1, GetImportedRequestCount());

  scoped_refptr<ServiceWorkerRegistration> registration =
      FindReadyRegistration(scope_url);
  ASSERT_TRUE(registration);
  ASSERT_TRUE(registration->active_version());
  const int64_t initial_version_id =
      registration->active_version()->version_id();

  static constexpr std::string_view kQueryActiveWorkerScript = R"(
    (async () => {
      const reg = await navigator.serviceWorker.ready;
      return await new Promise(resolve => {
        const channel = new MessageChannel();
        channel.port1.onmessage = e => resolve(e.data);
        reg.active.postMessage('ping', [channel.port2]);
      });
    })();
  )";
  EXPECT_EQ("v1", EvalJs(shell(), kQueryActiveWorkerScript));

  // 2. Serve an XSSI-prefixed JSON payload with a JavaScript MIME type from the
  // cross-site origin. During update check, ORB must block the response inside
  // the network service with ERR_BLOCKED_BY_ORB so no new worker version is
  // installed or streamed.
  SetImportedScriptResponseAndResetCount("text/javascript",
                                         ")]}'\n{\"item\":\"sample_data\"}\n");
  {
    if (UseHeaderClient()) {
      EXPECT_TRUE(
          header_browser_client->saw_browser_initiated_sw_script_factory());
      EXPECT_TRUE(
          header_browser_client->saw_factory_override_and_secure_dns_ptrs());
      header_browser_client->ResetObservedFactoryFlags();
    }
    const size_t headers_received_before_update =
        header_browser_client ? header_browser_client->headers_received_count()
                              : 0;
    base::Lock status_lock;
    std::optional<network::URLLoaderCompletionStatus> imported_status;
    URLLoaderInterceptor completion_observer(
        base::BindRepeating(
            [](URLLoaderInterceptor::RequestParams* params) { return false; }),
        base::BindLambdaForTesting(
            [&](const GURL& request_url,
                const network::URLLoaderCompletionStatus& status) {
              if (request_url == cross_site_import_url) {
                base::AutoLock auto_lock(status_lock);
                if (!imported_status.has_value()) {
                  imported_status = status;
                }
              }
            }));

    ASSERT_EQ("UPDATED", EvalJs(shell(), R"(
      (async () => {
        const reg = await navigator.serviceWorker.getRegistration('/');
        await reg.update();
        return 'UPDATED';
      })();
    )"));

    EXPECT_EQ(1, GetImportedRequestCount());
    {
      base::AutoLock auto_lock(status_lock);
      ASSERT_TRUE(imported_status.has_value());
      EXPECT_EQ(net::ERR_BLOCKED_BY_ORB, imported_status->error_code);
      EXPECT_TRUE(imported_status->should_report_orb_blocking);
      EXPECT_EQ(0u, imported_status->decoded_body_length.InBytes());
    }
    if (UseHeaderClient()) {
      EXPECT_TRUE(
          header_browser_client->saw_browser_initiated_sw_script_factory());
      EXPECT_TRUE(
          header_browser_client->saw_factory_override_and_secure_dns_ptrs());
      EXPECT_GT(header_browser_client->headers_received_count(),
                headers_received_before_update);
    }
  }
  EXPECT_EQ(nullptr, registration->installing_version());
  EXPECT_EQ(nullptr, registration->waiting_version());
  ASSERT_TRUE(registration->active_version());
  EXPECT_EQ(initial_version_id, registration->active_version()->version_id());
  EXPECT_EQ("v1", EvalJs(shell(), kQueryActiveWorkerScript));

  // 3. Serve valid updated JavaScript from the cross-site origin and verify
  // that legitimate cross-site script updates still succeed.
  SetImportedScriptResponseAndResetCount("text/javascript",
                                         "self.importedState = 'v2';\n");
  auto updated_activated =
      base::MakeRefCounted<WorkerActivatedObserver>(wrapper());
  updated_activated->Init();
  ASSERT_EQ("UPDATED", EvalJs(shell(), R"(
    (async () => {
      const reg = await navigator.serviceWorker.getRegistration('/');
      await reg.update();
      return 'UPDATED';
    })();
  )"));
  updated_activated->Wait();
  EXPECT_GE(GetImportedRequestCount(), 1);
  ASSERT_TRUE(registration->active_version());
  EXPECT_NE(initial_version_id, registration->active_version()->version_id());
  EXPECT_EQ("v2", EvalJs(shell(), kQueryActiveWorkerScript));
}

INSTANTIATE_TEST_SUITE_P(All,
                         ServiceWorkerUpdateCheckOrbBrowserTest,
                         testing::Bool());

namespace {

// Owns a ServiceWorkerHost and a RestrictedCookieManager bound through the
// host's BrowserInterfaceBroker, as a starting service worker would.
class ServiceWorkerHostCookieManager {
 public:
  ServiceWorkerHostCookieManager(
      ServiceWorkerVersion& version,
      base::WeakPtr<ServiceWorkerContextCore> context,
      ChildProcessId process_id)
      : host_(std::make_unique<ServiceWorkerHost>(
            provider_info_->host_remote.InitWithNewEndpointAndPassReceiver(),
            version,
            std::move(context))) {
    host_->CompleteStartWorkerPreparation(
        process_id, broker_.BindNewPipeAndPassReceiver(),
        interface_provider_.InitWithNewPipeAndPassRemote());
    broker_->GetInterface(cookie_manager_.BindNewPipeAndPassReceiver());
  }

  mojo::Remote<network::mojom::RestrictedCookieManager>& cookie_manager() {
    return cookie_manager_;
  }

  // Registers `listener` for cookie changes at `url`. Returns whether the
  // registration completed.
  [[nodiscard]] bool AddChangeListener(const GURL& url,
                                       TestCookieChangeListener& listener) {
    const url::Origin origin = url::Origin::Create(url);
    base::test::TestFuture<void> future;
    cookie_manager_->AddChangeListener(
        url, net::SiteForCookies::FromOrigin(origin), origin,
        net::StorageAccessApiStatus::kNone, listener.BindNewPipeAndPassRemote(),
        future.GetCallback());
    return future.Wait();
  }

 private:
  blink::mojom::ServiceWorkerProviderInfoForStartWorkerPtr provider_info_ =
      blink::mojom::ServiceWorkerProviderInfoForStartWorker::New();
  std::unique_ptr<ServiceWorkerHost> host_;
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker_;
  mojo::PendingReceiver<service_manager::mojom::InterfaceProvider>
      interface_provider_;
  mojo::Remote<network::mojom::RestrictedCookieManager> cookie_manager_;
};

// Fake RestrictedCookieManager backend that only supports AddChangeListener().
// It keeps the CookieChangeListener remote it receives, so tests can observe
// when the caller cancels the subscription by closing the pipe.
class ChangeListenerCapturingRestrictedCookieManager
    : public network::mojom::RestrictedCookieManagerInterceptorForTesting {
 public:
  explicit ChangeListenerCapturingRestrictedCookieManager(
      mojo::PendingReceiver<network::mojom::RestrictedCookieManager> receiver)
      : receiver_(this, std::move(receiver)) {}

  mojo::Remote<network::mojom::CookieChangeListener>& listener() {
    return listener_;
  }

  // network::mojom::RestrictedCookieManager:
  void AddChangeListener(
      const GURL& url,
      const net::SiteForCookies& site_for_cookies,
      const url::Origin& top_frame_origin,
      net::StorageAccessApiStatus storage_access_api_status,
      mojo::PendingRemote<network::mojom::CookieChangeListener> listener,
      AddChangeListenerCallback callback) override {
    listener_.Bind(std::move(listener));
    std::move(callback).Run();
  }

 private:
  // network::mojom::RestrictedCookieManagerInterceptorForTesting:
  network::mojom::RestrictedCookieManager* GetForwardingInterface() override {
    NOTREACHED();
  }

  mojo::Receiver<network::mojom::RestrictedCookieManager> receiver_;
  mojo::Remote<network::mojom::CookieChangeListener> listener_;
};

}  // namespace

// Verifies that ServiceWorkerHost's RestrictedCookieManager suppresses
// CookieChangeCause::EXPLICIT deletions (both bulk DeleteCookies and
// single-cookie DeleteCanonicalCookie) while still forwarding web-initiated
// EXPIRED_OVERWRITE deletions.
IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       RestrictedCookieManagerIgnoresExplicitDeletions) {
  StartServerAndNavigateToSetup();
  SetUpRegistration("/service_worker/worker.js");

  BrowserContext* browser_context =
      shell()->web_contents()->GetBrowserContext();
  StoragePartition* partition = browser_context->GetDefaultStoragePartition();
  const GURL scope_url = embedded_test_server()->GetURL("/service_worker/");

  ASSERT_TRUE(SetCookie(browser_context, scope_url, "bulk_cookie=1; path=/"));
  ASSERT_TRUE(SetCookie(browser_context, scope_url, "single_cookie=2; path=/"));
  ASSERT_TRUE(SetCookie(browser_context, scope_url, "web_cookie=3; path=/"));

  ServiceWorkerHostCookieManager worker_host(
      *version_, wrapper()->context()->AsWeakPtr(),
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID());
  TestCookieChangeListener change_listener;
  ASSERT_TRUE(worker_host.AddChangeListener(scope_url, change_listener));

  // 1. Bulk explicit deletion (Clear Browsing Data path).
  {
    auto filter = network::mojom::CookieDeletionFilter::New();
    filter->cookie_name = "bulk_cookie";
    base::test::TestFuture<uint32_t> delete_future;
    partition->GetCookieManagerForBrowserProcess()->DeleteCookies(
        std::move(filter), delete_future.GetCallback());
    EXPECT_EQ(1u, delete_future.Get());
  }

  // 2. Single-cookie explicit deletion (Site Settings / Page Info path).
  {
    net::CookieList cookies = GetBrowserCookiesSync(partition, scope_url);
    auto it = std::ranges::find(cookies, "single_cookie",
                                &net::CanonicalCookie::Name);
    ASSERT_NE(cookies.end(), it);
    base::test::TestFuture<bool> delete_future;
    partition->GetCookieManagerForBrowserProcess()->DeleteCanonicalCookie(
        *it, delete_future.GetCallback());
    EXPECT_TRUE(delete_future.Get());
  }

  // 3. Web-initiated deletion (EXPIRED_OVERWRITE) also flushes the ordered
  // CookieChangeListener pipe so any earlier EXPLICIT event would precede it.
  ASSERT_TRUE(
      SetCookie(browser_context, scope_url, "web_cookie=; max-age=0; path=/"));
  change_listener.WaitForChange();

  ASSERT_EQ(1u, change_listener.changes().size());
  EXPECT_EQ("web_cookie", change_listener.changes()[0].cookie.Name());
  EXPECT_EQ(net::CookieChangeCause::EXPIRED_OVERWRITE,
            change_listener.changes()[0].cause);
}

// Verifies that when a service worker closes its CookieChangeListener pipe,
// ServiceWorkerHost's RestrictedCookieManager closes the listener pipe it
// registered with the backend, which cancels the backend subscription, while
// the RestrictedCookieManager stays connected.
IN_PROC_BROWSER_TEST_F(
    ServiceWorkerVersionBrowserTest,
    RestrictedCookieManagerClosesBackendListenerOnClientDisconnect) {
  StartServerAndNavigateToSetup();
  SetUpRegistration("/service_worker/worker.js");

  HoldingRestrictedCookieManagerContentBrowserClient browser_client;
  ServiceWorkerHostCookieManager worker_host(
      *version_, wrapper()->context()->AsWeakPtr(),
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID());
  browser_client.WaitForBind();
  ChangeListenerCapturingRestrictedCookieManager backend(
      browser_client.TakeHeldReceiver());

  auto change_listener = std::make_unique<TestCookieChangeListener>();
  ASSERT_TRUE(worker_host.AddChangeListener(
      embedded_test_server()->GetURL("/service_worker/"), *change_listener));
  ASSERT_TRUE(backend.listener().is_connected());

  base::RunLoop backend_listener_disconnect_loop;
  backend.listener().set_disconnect_handler(
      backend_listener_disconnect_loop.QuitClosure());
  change_listener.reset();
  backend_listener_disconnect_loop.Run();

  worker_host.cookie_manager().FlushForTesting();
  EXPECT_TRUE(worker_host.cookie_manager().is_connected());
}

class ServiceWorkerRestrictedCookieManagerExplicitDeletionsDisabledTest
    : public ServiceWorkerVersionBrowserTest {
 public:
  ServiceWorkerRestrictedCookieManagerExplicitDeletionsDisabledTest() {
    scoped_feature_list_.InitAndDisableFeature(
        kServiceWorkerIgnoreExplicitCookieDeletions);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that disabling kServiceWorkerIgnoreExplicitCookieDeletions restores
// legacy delivery of CookieChangeCause::EXPLICIT notifications to workers.
IN_PROC_BROWSER_TEST_F(
    ServiceWorkerRestrictedCookieManagerExplicitDeletionsDisabledTest,
    DispatchesExplicitDeletionsWhenFeatureDisabled) {
  StartServerAndNavigateToSetup();
  SetUpRegistration("/service_worker/worker.js");

  BrowserContext* browser_context =
      shell()->web_contents()->GetBrowserContext();
  StoragePartition* partition = browser_context->GetDefaultStoragePartition();
  const GURL scope_url = embedded_test_server()->GetURL("/service_worker/");

  ASSERT_TRUE(SetCookie(browser_context, scope_url, "bulk_cookie=1; path=/"));

  ServiceWorkerHostCookieManager worker_host(
      *version_, wrapper()->context()->AsWeakPtr(),
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID());
  TestCookieChangeListener change_listener;
  ASSERT_TRUE(worker_host.AddChangeListener(scope_url, change_listener));

  base::test::TestFuture<uint32_t> delete_future;
  partition->GetCookieManagerForBrowserProcess()->DeleteCookies(
      network::mojom::CookieDeletionFilter::New(), delete_future.GetCallback());
  EXPECT_EQ(1u, delete_future.Get());

  change_listener.WaitForChange();
  ASSERT_EQ(1u, change_listener.changes().size());
  EXPECT_EQ("bulk_cookie", change_listener.changes()[0].cookie.Name());
  EXPECT_EQ(net::CookieChangeCause::EXPLICIT,
            change_listener.changes()[0].cause);
}

// End-to-end regression test for b/567004843: Clear Browsing Data must not
// deliver deleted cookie names to a surviving Service Worker's
// cookieStore 'change' listener, while leaving Window listeners unchanged.
IN_PROC_BROWSER_TEST_F(ServiceWorkerVersionBrowserTest,
                       ClearBrowsingDataDoesNotLeakCookieNameToServiceWorker) {
  embedded_test_server()->RegisterRequestHandler(base::BindLambdaForTesting(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/service_worker/cbd_cookie_change_sw.js") {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/javascript");
        response->set_content(R"(
          self.addEventListener('install', e => self.skipWaiting());
          const deleted = [];
          const sentinelDeleted = Promise.withResolvers();
          self.cookieStore.addEventListener('change', event => {
            for (const cookie of event.deleted) {
              deleted.push(cookie.name);
              if (cookie.name === 'sentinel') {
                sentinelDeleted.resolve();
              }
              if (cookie.name.startsWith('rand_')) {
                self.cookieStore.set({
                  name: cookie.name,
                  value: 'recovered',
                  expires: Date.now() + 86400000,
                  path: '/',
                }).catch(() => {});
              }
            }
          });
          self.addEventListener('activate', e => e.waitUntil((async () => {
            await clients.claim();
            // Flush the SW's RestrictedCookieManager pipe so AddChangeListener
            // is registered before navigator.serviceWorker.ready resolves.
            await self.cookieStore.getAll();
          })()));
          // Replies with the deleted cookie names once the sentinel deletion
          // has been observed.
          self.addEventListener('message', event => {
            event.waitUntil(sentinelDeleted.promise.then(() => {
              event.ports[0].postMessage(deleted);
            }));
          });
        )");
        return response;
      }));

  StartServerAndNavigateToSetup();

  ASSERT_EQ("ready", EvalJs(shell(), R"(
    (async () => {
      window.windowDeleted = [];
      window.windowSentinelDeleted = Promise.withResolvers();
      window.cookieStore.addEventListener('change', event => {
        for (const cookie of event.deleted) {
          window.windowDeleted.push(cookie.name);
          if (cookie.name === 'sentinel') {
            window.windowSentinelDeleted.resolve();
          }
        }
      });

      const reg = await navigator.serviceWorker.register(
          '/service_worker/cbd_cookie_change_sw.js',
          {scope: '/service_worker/'});
      await navigator.serviceWorker.ready;
      window.sw = reg.active;

      await window.cookieStore.set({
        name: 'rand_tracking_id',
        value: '1',
        expires: Date.now() + 3600000,
        path: '/',
      });
      return 'ready';
    })();
  )"));

  BrowserContext* browser_context =
      shell()->web_contents()->GetBrowserContext();
  StoragePartition* partition = browser_context->GetDefaultStoragePartition();
  const GURL worker_url = embedded_test_server()->GetURL("/service_worker/");
  ASSERT_EQ(1u, GetBrowserCookiesSync(partition, worker_url).size());
  ASSERT_EQ("rand_tracking_id=1", EvalJs(shell(), "document.cookie"));

  // Clear cookies while the Service Worker survives (time-range CBD scenario).
  BrowsingDataRemover* remover = browser_context->GetBrowsingDataRemover();
  BrowsingDataRemoverCompletionObserver completion_observer(remover);
  remover->RemoveAndReply(
      base::Time(), base::Time::Max(), BrowsingDataRemover::DATA_TYPE_COOKIES,
      BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB, &completion_observer);
  completion_observer.BlockUntilCompletion();

  // Flush both the Window and Service Worker CookieChangeListener pipes with a
  // web-initiated deletion sentinel. Each pipe is ordered, so once a listener
  // observes the sentinel deletion, it has observed any earlier deletion.
  EXPECT_EQ("ok", EvalJs(shell(), R"(
    (async () => {
      await window.cookieStore.set({name: 'sentinel', value: '1', path: '/'});
      await window.cookieStore.delete({name: 'sentinel', path: '/'});

      const [swDeleted] = await Promise.all([
        new Promise(resolve => {
          const channel = new MessageChannel();
          channel.port1.onmessage = e => resolve(e.data);
          window.sw.postMessage('get', [channel.port2]);
        }),
        window.windowSentinelDeleted.promise,
      ]);
      if (swDeleted.includes('rand_tracking_id')) {
        return 'sw leaked rand_tracking_id';
      }
      if (!window.windowDeleted.includes('rand_tracking_id')) {
        return 'window missing rand_tracking_id';
      }
      return 'ok';
    })();
  )"));

  EXPECT_THAT(GetBrowserCookiesSync(partition, worker_url), testing::IsEmpty());
  EXPECT_EQ("", EvalJs(shell(), "document.cookie"));
}

}  // namespace content

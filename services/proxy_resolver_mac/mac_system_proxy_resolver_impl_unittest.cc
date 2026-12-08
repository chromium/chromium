// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/proxy_resolver_mac/mac_system_proxy_resolver_impl.h"

#include <CFNetwork/CFNetwork.h>
#include <CoreFoundation/CoreFoundation.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/apple/scoped_cftyperef.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/sys_string_conversions.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/net_errors.h"
#include "net/proxy_resolution/mac/mac_proxy_resolution_status.h"
#include "net/proxy_resolution/proxy_list.h"
#include "services/proxy_resolver/public/mojom/system_proxy_resolver.mojom.h"
#include "services/proxy_resolver_mac/mac_api_wrapper/mac_api_wrapper.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace proxy_resolver_mac {
namespace {

base::apple::ScopedCFTypeRef<CFDictionaryRef> CreateProxyTypeDictionary(
    CFStringRef proxy_type) {
  const void* keys[] = {kCFProxyTypeKey};
  const void* values[] = {proxy_type};
  return base::apple::ScopedCFTypeRef<CFDictionaryRef>(CFDictionaryCreate(
      kCFAllocatorDefault, keys, values, 1, &kCFTypeDictionaryKeyCallBacks,
      &kCFTypeDictionaryValueCallBacks));
}

// Creates a DIRECT (kCFProxyTypeNone) entry as returned by
// CFNetworkCopyProxiesForURL.
base::apple::ScopedCFTypeRef<CFDictionaryRef>
CreateProxyDictionaryForProxyTypeNone() {
  return CreateProxyTypeDictionary(kCFProxyTypeNone);
}

// Creates a CFDictionary representing a proxy entry as returned by
// CFNetworkCopyProxiesForURL. `proxy_type` is one of the kCFProxyType*
// constants (e.g. kCFProxyTypeHTTP, kCFProxyTypeSOCKS). `host` is the proxy
// hostname and `port` is the proxy port number. Must not be called with
// kCFProxyTypeNone; use CreateProxyDictionaryForProxyTypeNone() instead.
base::apple::ScopedCFTypeRef<CFDictionaryRef>
CreateProxyDictionary(CFStringRef proxy_type, std::string_view host, int port) {
  CHECK(!CFEqual(proxy_type, kCFProxyTypeNone));

  auto host_ref = base::SysUTF8ToCFStringRef(host);
  base::apple::ScopedCFTypeRef<CFNumberRef> port_ref(
      CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &port));

  const void* keys[] = {kCFProxyTypeKey, kCFProxyHostNameKey,
                        kCFProxyPortNumberKey};
  const void* values[] = {proxy_type, host_ref.get(), port_ref.get()};
  return base::apple::ScopedCFTypeRef<CFDictionaryRef>(CFDictionaryCreate(
      kCFAllocatorDefault, keys, values, 3, &kCFTypeDictionaryKeyCallBacks,
      &kCFTypeDictionaryValueCallBacks));
}

// Creates a PAC URL proxy dictionary entry. `pac_url` is the URL of the PAC
// script.
base::apple::ScopedCFTypeRef<CFDictionaryRef> CreatePacUrlProxyDictionary(
    std::string_view pac_url) {
  auto url_string = base::SysUTF8ToCFStringRef(pac_url);
  base::apple::ScopedCFTypeRef<CFURLRef> url_ref(
      CFURLCreateWithString(kCFAllocatorDefault, url_string.get(), nullptr));

  const void* keys[] = {kCFProxyTypeKey, kCFProxyAutoConfigurationURLKey};
  const void* values[] = {kCFProxyTypeAutoConfigurationURL, url_ref.get()};
  return base::apple::ScopedCFTypeRef<CFDictionaryRef>(CFDictionaryCreate(
      kCFAllocatorDefault, keys, values, 2, &kCFTypeDictionaryKeyCallBacks,
      &kCFTypeDictionaryValueCallBacks));
}

// Creates a PAC JavaScript proxy dictionary entry. `script` is the inline
// JavaScript source for proxy auto-configuration.
base::apple::ScopedCFTypeRef<CFDictionaryRef>
CreatePacJavaScriptProxyDictionary(std::string_view script) {
  auto script_string = base::SysUTF8ToCFStringRef(script);

  const void* keys[] = {kCFProxyTypeKey,
                        kCFProxyAutoConfigurationJavaScriptKey};
  const void* values[] = {kCFProxyTypeAutoConfigurationJavaScript,
                          script_string.get()};
  return base::apple::ScopedCFTypeRef<CFDictionaryRef>(CFDictionaryCreate(
      kCFAllocatorDefault, keys, values, 2, &kCFTypeDictionaryKeyCallBacks,
      &kCFTypeDictionaryValueCallBacks));
}

// Helper to create a CFArray of proxy dictionaries.
base::apple::ScopedCFTypeRef<CFArrayRef> CreateProxyArray(
    std::initializer_list<CFDictionaryRef> dicts) {
  return base::apple::ScopedCFTypeRef<CFArrayRef>(
      CFArrayCreate(kCFAllocatorDefault,
                    reinterpret_cast<const void**>(
                        const_cast<CFDictionaryRef*>(dicts.begin())),
                    dicts.size(), &kCFTypeArrayCallBacks));
}

// Helper to create an empty but valid proxy settings dictionary.
base::apple::ScopedCFTypeRef<CFDictionaryRef> CreateEmptyProxySettings() {
  return base::apple::ScopedCFTypeRef<CFDictionaryRef>(CFDictionaryCreate(
      kCFAllocatorDefault, nullptr, nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
      &kCFTypeDictionaryValueCallBacks));
}

class FakePacRequest : public MacAPIWrapper::PacRequest {
 public:
  explicit FakePacRequest(MacAPIWrapper::PacResultCallback callback)
      : callback_(std::move(callback)) {}

  base::WeakPtr<FakePacRequest> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

  void Complete(int net_error,
                net::ProxyList proxies = {},
                base::apple::ScopedCFTypeRef<CFErrorRef> error =
                    base::apple::ScopedCFTypeRef<CFErrorRef>()) {
    // Completion can destroy the request.
    auto callback = std::move(callback_);
    std::move(callback).Run(net_error, std::move(proxies), std::move(error));
  }

 private:
  MacAPIWrapper::PacResultCallback callback_;
  base::WeakPtrFactory<FakePacRequest> weak_factory_{this};
};

// Mock implementation of MacAPIWrapper for unit testing.
class MockMacAPIWrapper : public MacAPIWrapper {
 public:
  MockMacAPIWrapper() = default;
  ~MockMacAPIWrapper() override = default;

  MockMacAPIWrapper(const MockMacAPIWrapper&) = delete;
  MockMacAPIWrapper& operator=(const MockMacAPIWrapper&) = delete;

  // MacAPIWrapper implementation:
  base::apple::ScopedCFTypeRef<CFDictionaryRef> CopyProxies() override {
    ++copy_proxies_call_count_;
    return copy_proxies_result_;
  }

  base::apple::ScopedCFTypeRef<CFArrayRef> CopyProxiesForURL(
      const GURL& url,
      CFDictionaryRef proxy_settings) override {
    ++copy_proxies_for_url_call_count_;
    last_url_ = url;
    return copy_proxies_for_url_result_;
  }

  std::unique_ptr<PacRequest> ExecutePacFromUrl(
      CFURLRef pac_url,
      const GURL& query_url,
      PacResultCallback callback) override {
    last_pac_was_inline_ = false;
    last_pac_source_ = base::SysCFStringRefToUTF8(CFURLGetString(pac_url));
    last_pac_query_url_ = query_url;
    return MakePacRequest(std::move(callback));
  }

  std::unique_ptr<PacRequest> ExecutePacScript(
      CFStringRef script,
      const GURL& query_url,
      PacResultCallback callback) override {
    last_pac_was_inline_ = true;
    last_pac_source_ = base::SysCFStringRefToUTF8(script);
    last_pac_query_url_ = query_url;
    return MakePacRequest(std::move(callback));
  }

  base::WeakPtr<FakePacRequest> pac_request() const { return pac_request_; }
  bool last_pac_was_inline() const { return last_pac_was_inline_; }
  const std::string& last_pac_source() const { return last_pac_source_; }
  const GURL& last_pac_query_url() const { return last_pac_query_url_; }
  int pac_start_count() const { return pac_start_count_; }

  // Test configuration methods:

  void set_fail_pac_start(bool fail_pac_start) {
    fail_pac_start_ = fail_pac_start;
  }

  // Sets the CFDictionaryRef to return from CopyProxies(). Pass nullptr to
  // simulate failure.
  void set_copy_proxies_result(
      base::apple::ScopedCFTypeRef<CFDictionaryRef> result) {
    copy_proxies_result_ = std::move(result);
  }

  // Sets the result for CopyProxiesForURL().
  void set_copy_proxies_for_url_result(
      base::apple::ScopedCFTypeRef<CFArrayRef> result) {
    copy_proxies_for_url_result_ = std::move(result);
  }

  // Returns the number of times CopyProxies() was called.
  int copy_proxies_call_count() const { return copy_proxies_call_count_; }

  // Returns the number of times CopyProxiesForURL() was called.
  int copy_proxies_for_url_call_count() const {
    return copy_proxies_for_url_call_count_;
  }

  // Returns the last URL passed to CopyProxiesForURL().
  const std::optional<GURL>& last_url() const { return last_url_; }

 private:
  std::unique_ptr<PacRequest> MakePacRequest(PacResultCallback callback) {
    ++pac_start_count_;
    if (fail_pac_start_) {
      return nullptr;
    }
    auto request = std::make_unique<FakePacRequest>(std::move(callback));
    pac_request_ = request->GetWeakPtr();
    return request;
  }

  base::apple::ScopedCFTypeRef<CFDictionaryRef> copy_proxies_result_;
  base::apple::ScopedCFTypeRef<CFArrayRef> copy_proxies_for_url_result_;
  int copy_proxies_call_count_ = 0;
  int copy_proxies_for_url_call_count_ = 0;
  int pac_start_count_ = 0;
  std::optional<GURL> last_url_;
  bool fail_pac_start_ = false;
  bool last_pac_was_inline_ = false;
  std::string last_pac_source_;
  GURL last_pac_query_url_;
  base::WeakPtr<FakePacRequest> pac_request_;
};

class MacSystemProxyResolverImplTest : public testing::Test {
 public:
  MacSystemProxyResolverImplTest() = default;
  ~MacSystemProxyResolverImplTest() override = default;

 protected:
  using ResolutionFuture = base::test::TestFuture<
      const net::ProxyList&,
      proxy_resolver::mojom::SystemProxyResolutionStatusPtr>;

  void CreateResolver(std::unique_ptr<MockMacAPIWrapper> mock_wrapper) {
    resolver_impl_ = std::make_unique<MacSystemProxyResolverImpl>(
        resolver_.BindNewPipeAndPassReceiver(), std::move(mock_wrapper));
  }

  MockMacAPIWrapper& CreatePacResolver(CFDictionaryRef entry,
                                       bool fail_pac_start = false) {
    auto mock = std::make_unique<MockMacAPIWrapper>();
    mock->set_copy_proxies_result(CreateEmptyProxySettings());
    mock->set_copy_proxies_for_url_result(CreateProxyArray({entry}));
    mock->set_fail_pac_start(fail_pac_start);
    auto& wrapper = *mock;
    CreateResolver(std::move(mock));
    return wrapper;
  }

  void ExpectPacFailure(ResolutionFuture& result,
                        net::MacProxyResolutionStatus expected_status,
                        int expected_os_error = 0) {
    const auto& [proxies, status] = result.Get();
    ASSERT_TRUE(status);
    EXPECT_FALSE(status->is_success);
    EXPECT_EQ(expected_status, status->mac_proxy_status);
    EXPECT_EQ(expected_os_error, status->os_error);
    EXPECT_TRUE(proxies.IsEmpty());
  }

  void GetProxyForUrl(const GURL& url) {
    base::RunLoop run_loop;
    resolver_->GetProxyForUrl(
        url, base::BindOnce(
                 &MacSystemProxyResolverImplTest::OnGetProxyForUrlComplete,
                 base::Unretained(this), run_loop.QuitClosure()));
    run_loop.Run();
  }

  void StartGetProxyForUrl(ResolutionFuture& result,
                           const GURL& url = GURL("https://example.test")) {
    resolver_->GetProxyForUrl(url, result.GetCallback());
    resolver_.FlushForTesting();
  }

  void RunUntilIdle() { task_environment_.RunUntilIdle(); }

  void FastForwardBy(base::TimeDelta delay) {
    task_environment_.FastForwardBy(delay);
  }

  void OnGetProxyForUrlComplete(
      base::OnceClosure quit_closure,
      const net::ProxyList& proxy_list,
      proxy_resolver::mojom::SystemProxyResolutionStatusPtr status) {
    last_proxy_list_ = proxy_list;
    last_status_ = std::move(status);
    std::move(quit_closure).Run();
  }

  const net::ProxyList& last_proxy_list() const { return last_proxy_list_; }

  const proxy_resolver::mojom::SystemProxyResolutionStatusPtr& last_status()
      const {
    return last_status_;
  }

  bool IsResolverBound() const { return resolver_.is_bound(); }

  bool IsResolverConnected() const { return resolver_.is_connected(); }

  void ResetResolverImpl() { resolver_impl_.reset(); }

  void ResetResolverRemote() { resolver_.reset(); }

 private:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  mojo::Remote<proxy_resolver::mojom::SystemProxyResolver> resolver_;
  std::unique_ptr<MacSystemProxyResolverImpl> resolver_impl_;

  net::ProxyList last_proxy_list_;
  proxy_resolver::mojom::SystemProxyResolutionStatusPtr last_status_;
};

// Tests that GetProxyForUrl returns an error when CopyProxies() fails.
TEST_F(MacSystemProxyResolverImplTest, GetProxyForUrlFailsOnCopyProxiesError) {
  auto mock = std::make_unique<MockMacAPIWrapper>();
  // Don't set any result - CopyProxies() will return nullptr.
  CreateResolver(std::move(mock));

  GetProxyForUrl(GURL("https://example.com"));

  ASSERT_TRUE(last_status());
  EXPECT_FALSE(last_status()->is_success);
  EXPECT_EQ(last_status()->mac_proxy_status,
            net::MacProxyResolutionStatus::kSystemConfigurationError);
  EXPECT_TRUE(last_proxy_list().IsEmpty());
}

// Tests that GetProxyForUrl returns an error when CopyProxiesForURL() fails.
TEST_F(MacSystemProxyResolverImplTest,
       GetProxyForUrlFailsOnCopyProxiesForURLError) {
  auto mock = std::make_unique<MockMacAPIWrapper>();
  mock->set_copy_proxies_result(CreateEmptyProxySettings());
  // Don't set CopyProxiesForURL result - it will return nullptr.
  CreateResolver(std::move(mock));

  GetProxyForUrl(GURL("https://example.com"));

  ASSERT_TRUE(last_status());
  EXPECT_FALSE(last_status()->is_success);
  EXPECT_EQ(last_status()->mac_proxy_status,
            net::MacProxyResolutionStatus::kCFNetworkResolutionError);
  EXPECT_TRUE(last_proxy_list().IsEmpty());
}

// Tests successful HTTP proxy resolution.
TEST_F(MacSystemProxyResolverImplTest, SuccessfulHttpProxyResolution) {
  auto mock = std::make_unique<MockMacAPIWrapper>();
  mock->set_copy_proxies_result(CreateEmptyProxySettings());

  auto proxy_dict = CreateProxyDictionary(kCFProxyTypeHTTP, "proxy.test", 8080);
  mock->set_copy_proxies_for_url_result(CreateProxyArray({proxy_dict.get()}));
  CreateResolver(std::move(mock));

  GetProxyForUrl(GURL("https://example.com"));

  ASSERT_TRUE(last_status());
  EXPECT_TRUE(last_status()->is_success);
  EXPECT_EQ(last_status()->mac_proxy_status,
            net::MacProxyResolutionStatus::kOk);
  EXPECT_FALSE(last_proxy_list().IsEmpty());
  EXPECT_EQ(last_proxy_list().ToDebugString(), "PROXY proxy.test:8080");
}

// Tests resolution returning DIRECT (no proxy).
TEST_F(MacSystemProxyResolverImplTest, DirectProxyResolution) {
  auto mock = std::make_unique<MockMacAPIWrapper>();
  mock->set_copy_proxies_result(CreateEmptyProxySettings());

  auto proxy_dict = CreateProxyDictionaryForProxyTypeNone();
  mock->set_copy_proxies_for_url_result(CreateProxyArray({proxy_dict.get()}));
  CreateResolver(std::move(mock));

  GetProxyForUrl(GURL("https://example.com"));

  ASSERT_TRUE(last_status());
  EXPECT_TRUE(last_status()->is_success);
  EXPECT_EQ(last_status()->mac_proxy_status,
            net::MacProxyResolutionStatus::kOk);
  EXPECT_FALSE(last_proxy_list().IsEmpty());
  EXPECT_EQ(last_proxy_list().ToDebugString(), "DIRECT");
}

// Tests resolution with a mixed proxy list (HTTP + SOCKS + DIRECT).
TEST_F(MacSystemProxyResolverImplTest, MixedProxyList) {
  auto mock = std::make_unique<MockMacAPIWrapper>();
  mock->set_copy_proxies_result(CreateEmptyProxySettings());

  auto http_dict =
      CreateProxyDictionary(kCFProxyTypeHTTP, "http-proxy.test", 8080);
  auto socks_dict =
      CreateProxyDictionary(kCFProxyTypeSOCKS, "socks-proxy.test", 1080);
  auto direct_dict = CreateProxyDictionaryForProxyTypeNone();
  mock->set_copy_proxies_for_url_result(
      CreateProxyArray({http_dict.get(), socks_dict.get(), direct_dict.get()}));
  CreateResolver(std::move(mock));

  GetProxyForUrl(GURL("https://example.com"));

  ASSERT_TRUE(last_status());
  EXPECT_TRUE(last_status()->is_success);
  EXPECT_EQ(last_status()->mac_proxy_status,
            net::MacProxyResolutionStatus::kOk);
  EXPECT_FALSE(last_proxy_list().IsEmpty());
  EXPECT_EQ(last_proxy_list().ToDebugString(),
            "PROXY http-proxy.test:8080;SOCKS5 socks-proxy.test:1080;DIRECT");
}

// Tests that an empty proxy array returns kEmptyProxyList.
TEST_F(MacSystemProxyResolverImplTest, EmptyProxyArray) {
  auto mock = std::make_unique<MockMacAPIWrapper>();
  mock->set_copy_proxies_result(CreateEmptyProxySettings());

  // Create an empty array.
  mock->set_copy_proxies_for_url_result(
      base::apple::ScopedCFTypeRef<CFArrayRef>(CFArrayCreate(
          kCFAllocatorDefault, nullptr, 0, &kCFTypeArrayCallBacks)));
  CreateResolver(std::move(mock));

  GetProxyForUrl(GURL("https://example.com"));

  ASSERT_TRUE(last_status());
  EXPECT_FALSE(last_status()->is_success);
  EXPECT_EQ(last_status()->mac_proxy_status,
            net::MacProxyResolutionStatus::kEmptyProxyList);
  EXPECT_TRUE(last_proxy_list().IsEmpty());
}

TEST_F(MacSystemProxyResolverImplTest, PacUrlFetchFailureReturnsError) {
  auto pac_url =
      CreatePacUrlProxyDictionary("http://wpad.example.com/proxy.pac");
  auto& wrapper = CreatePacResolver(pac_url.get());

  ResolutionFuture result;
  StartGetProxyForUrl(result);
  ASSERT_TRUE(wrapper.pac_request());
  base::apple::ScopedCFTypeRef<CFErrorRef> error(
      CFErrorCreate(nullptr, kCFErrorDomainCFNetwork,
                    kCFURLErrorCannotConnectToHost, nullptr));
  wrapper.pac_request()->Complete(net::ERR_FAILED, {}, std::move(error));

  ExpectPacFailure(result, net::MacProxyResolutionStatus::kPacScriptFetchFailed,
                   kCFURLErrorCannotConnectToHost);
}

enum class PacType { kUrl, kInlineScript };

class MacSystemProxyResolverImplPacTest
    : public MacSystemProxyResolverImplTest,
      public testing::WithParamInterface<PacType> {
 protected:
  base::apple::ScopedCFTypeRef<CFDictionaryRef> CreatePacEntry() {
    if (GetParam() == PacType::kUrl) {
      return CreatePacUrlProxyDictionary("https://wpad.example.test/pac");
    }
    return CreatePacJavaScriptProxyDictionary(
        "function FindProxyForURL(url, host) { return 'DIRECT'; }");
  }
};

TEST_P(MacSystemProxyResolverImplPacTest, PacFileErrorIsExecutionFailure) {
  auto entry = CreatePacEntry();
  auto& wrapper = CreatePacResolver(entry.get());

  ResolutionFuture result;
  StartGetProxyForUrl(result);
  ASSERT_TRUE(wrapper.pac_request());
  base::apple::ScopedCFTypeRef<CFErrorRef> error(CFErrorCreate(
      nullptr, kCFErrorDomainCFNetwork, kCFErrorPACFileError, nullptr));
  wrapper.pac_request()->Complete(net::ERR_FAILED, {}, std::move(error));

  ExpectPacFailure(result,
                   net::MacProxyResolutionStatus::kPacScriptExecutionFailed,
                   kCFErrorPACFileError);
}

TEST_P(MacSystemProxyResolverImplPacTest, PacSourceKeyMissing) {
  auto entry = CreateProxyTypeDictionary(
      GetParam() == PacType::kUrl ? kCFProxyTypeAutoConfigurationURL
                                  : kCFProxyTypeAutoConfigurationJavaScript);
  auto& wrapper = CreatePacResolver(entry.get());

  ResolutionFuture result;
  StartGetProxyForUrl(result);

  ExpectPacFailure(
      result, net::MacProxyResolutionStatus::kCFNetworkExecutePacScriptFailed);
  EXPECT_EQ(0, wrapper.pac_start_count());
}

TEST_P(MacSystemProxyResolverImplPacTest, PacStartReturnsNull) {
  auto entry = CreatePacEntry();
  auto& wrapper = CreatePacResolver(entry.get(), /*fail_pac_start=*/true);

  ResolutionFuture result;
  StartGetProxyForUrl(result);

  ExpectPacFailure(
      result, net::MacProxyResolutionStatus::kCFNetworkExecutePacScriptFailed);
  EXPECT_EQ(1, wrapper.pac_start_count());
  EXPECT_EQ(GetParam() == PacType::kInlineScript,
            wrapper.last_pac_was_inline());
}

TEST_P(MacSystemProxyResolverImplPacTest, ForwardsPacArguments) {
  const bool is_url = GetParam() == PacType::kUrl;
  const std::string_view source =
      is_url ? "https://wpad.example.test/proxy.pac"
             : "function FindProxyForURL(url, host) { return 'DIRECT'; }";
  auto entry = is_url ? CreatePacUrlProxyDictionary(source)
                      : CreatePacJavaScriptProxyDictionary(source);
  auto& wrapper = CreatePacResolver(entry.get());

  const GURL query_url("https://example.test/page");
  ResolutionFuture result;
  StartGetProxyForUrl(result, query_url);

  ASSERT_TRUE(wrapper.pac_request());
  EXPECT_EQ(!is_url, wrapper.last_pac_was_inline());
  EXPECT_EQ(source, wrapper.last_pac_source());
  EXPECT_EQ(query_url, wrapper.last_pac_query_url());
}

INSTANTIATE_TEST_SUITE_P(PacType,
                         MacSystemProxyResolverImplPacTest,
                         testing::Values(PacType::kUrl, PacType::kInlineScript),
                         [](const testing::TestParamInfo<PacType>& info) {
                           return info.param == PacType::kUrl ? "Url"
                                                              : "InlineScript";
                         });

TEST_F(MacSystemProxyResolverImplTest, PacNetErrorWithoutCFError) {
  auto entry = CreatePacUrlProxyDictionary("https://wpad.example.test/pac");
  auto& wrapper = CreatePacResolver(entry.get());
  ResolutionFuture result;
  StartGetProxyForUrl(result);
  ASSERT_TRUE(wrapper.pac_request());

  wrapper.pac_request()->Complete(net::ERR_FAILED);

  ExpectPacFailure(
      result, net::MacProxyResolutionStatus::kCFNetworkExecutePacScriptFailed);
}

TEST_F(MacSystemProxyResolverImplTest, PacSuccessWithEmptyProxyList) {
  auto entry = CreatePacUrlProxyDictionary("https://wpad.example.test/pac");
  auto& wrapper = CreatePacResolver(entry.get());
  ResolutionFuture result;
  StartGetProxyForUrl(result);
  ASSERT_TRUE(wrapper.pac_request());

  wrapper.pac_request()->Complete(net::OK);

  ExpectPacFailure(result, net::MacProxyResolutionStatus::kEmptyProxyList);
}

TEST_F(MacSystemProxyResolverImplTest, EmptyPacResultPreservesEarlierFailure) {
  auto pac_url = CreatePacUrlProxyDictionary("https://wpad.example.test/pac");
  auto script = CreatePacJavaScriptProxyDictionary(
      "function FindProxyForURL(url, host) { return ''; }");
  auto mock = std::make_unique<MockMacAPIWrapper>();
  mock->set_copy_proxies_result(CreateEmptyProxySettings());
  mock->set_copy_proxies_for_url_result(
      CreateProxyArray({pac_url.get(), script.get()}));
  auto* wrapper = mock.get();
  CreateResolver(std::move(mock));

  ResolutionFuture result;
  StartGetProxyForUrl(result);
  auto first_request = wrapper->pac_request();
  ASSERT_TRUE(first_request);
  base::apple::ScopedCFTypeRef<CFErrorRef> error(
      CFErrorCreate(nullptr, kCFErrorDomainCFNetwork,
                    kCFURLErrorCannotConnectToHost, nullptr));
  first_request->Complete(net::ERR_FAILED, {}, std::move(error));

  ASSERT_FALSE(first_request);
  ASSERT_TRUE(wrapper->pac_request());
  EXPECT_TRUE(wrapper->last_pac_was_inline());
  wrapper->pac_request()->Complete(net::OK);

  ExpectPacFailure(result, net::MacProxyResolutionStatus::kPacScriptFetchFailed,
                   kCFURLErrorCannotConnectToHost);
}

TEST_F(MacSystemProxyResolverImplTest, PacResultsPreserveSystemOrder) {
  auto mock = std::make_unique<MockMacAPIWrapper>();
  mock->set_copy_proxies_result(CreateEmptyProxySettings());
  auto first = CreateProxyDictionary(kCFProxyTypeHTTP, "first.test", 80);
  auto pac_url = CreatePacUrlProxyDictionary("http://wpad.example.test/pac");
  auto script = CreatePacJavaScriptProxyDictionary(
      "function FindProxyForURL(url, host) { return 'PROXY third.test:80'; }");
  auto direct = CreateProxyDictionaryForProxyTypeNone();
  mock->set_copy_proxies_for_url_result(CreateProxyArray(
      {first.get(), pac_url.get(), script.get(), direct.get()}));
  auto* wrapper = mock.get();
  CreateResolver(std::move(mock));

  ResolutionFuture result;
  StartGetProxyForUrl(result);
  auto url_request = wrapper->pac_request();
  ASSERT_TRUE(url_request);
  EXPECT_FALSE(wrapper->last_pac_was_inline());
  net::ProxyList url_proxies;
  url_proxies.SetFromPacString("PROXY second.test:80");
  url_request->Complete(net::OK, std::move(url_proxies));

  ASSERT_FALSE(url_request);
  ASSERT_TRUE(wrapper->pac_request());
  EXPECT_TRUE(wrapper->last_pac_was_inline());
  net::ProxyList script_proxies;
  script_proxies.SetFromPacString("PROXY third.test:80");
  wrapper->pac_request()->Complete(net::OK, std::move(script_proxies));

  const auto& [proxies, status] = result.Get();
  ASSERT_TRUE(status);
  EXPECT_TRUE(status->is_success);
  EXPECT_EQ(
      "PROXY first.test:80;PROXY second.test:80;PROXY third.test:80;DIRECT",
      proxies.ToPacString());
}

TEST_F(MacSystemProxyResolverImplTest,
       ConcurrentPacRequestsCompleteOutOfOrder) {
  auto entry =
      CreatePacUrlProxyDictionary("https://wpad.example.test/proxy.pac");
  auto& wrapper = CreatePacResolver(entry.get());

  ResolutionFuture first_result;
  StartGetProxyForUrl(first_result, GURL("https://first.test"));
  auto first_request = wrapper.pac_request();

  ResolutionFuture second_result;
  StartGetProxyForUrl(second_result, GURL("https://second.test"));
  auto second_request = wrapper.pac_request();

  ASSERT_TRUE(first_request);
  ASSERT_TRUE(second_request);
  ASSERT_NE(first_request.get(), second_request.get());

  net::ProxyList second_proxies;
  second_proxies.SetFromPacString("PROXY second.test:80");
  second_request->Complete(net::OK, std::move(second_proxies));
  RunUntilIdle();

  ASSERT_TRUE(second_result.IsReady());
  EXPECT_FALSE(first_result.IsReady());
  ASSERT_TRUE(first_request);
  const auto& [second_list, second_status] = second_result.Get();
  ASSERT_TRUE(second_status);
  EXPECT_TRUE(second_status->is_success);
  EXPECT_EQ("PROXY second.test:80", second_list.ToPacString());

  net::ProxyList first_proxies;
  first_proxies.SetFromPacString("PROXY first.test:80");
  first_request->Complete(net::OK, std::move(first_proxies));
  RunUntilIdle();

  ASSERT_TRUE(first_result.IsReady());
  const auto& [first_list, first_status] = first_result.Get();
  ASSERT_TRUE(first_status);
  EXPECT_TRUE(first_status->is_success);
  EXPECT_EQ("PROXY first.test:80", first_list.ToPacString());
}

TEST_F(MacSystemProxyResolverImplTest, PacUrlTimeoutFallsBackToDirect) {
  auto mock = std::make_unique<MockMacAPIWrapper>();
  mock->set_copy_proxies_result(CreateEmptyProxySettings());
  auto pac_url = CreatePacUrlProxyDictionary("https://wpad.example.test/pac");
  auto direct = CreateProxyDictionaryForProxyTypeNone();
  mock->set_copy_proxies_for_url_result(
      CreateProxyArray({pac_url.get(), direct.get()}));
  auto* wrapper = mock.get();
  CreateResolver(std::move(mock));

  ResolutionFuture result;
  StartGetProxyForUrl(result);
  auto request = wrapper->pac_request();
  ASSERT_TRUE(request);
  FastForwardBy(base::Seconds(29));
  EXPECT_FALSE(result.IsReady());
  EXPECT_TRUE(request);
  FastForwardBy(base::Seconds(1));
  ASSERT_TRUE(result.IsReady());
  EXPECT_FALSE(request);

  const auto& [proxies, status] = result.Get();
  ASSERT_TRUE(status);
  EXPECT_TRUE(status->is_success);
  EXPECT_EQ(0, status->os_error);
  EXPECT_EQ("DIRECT", proxies.ToPacString());
}

TEST_F(MacSystemProxyResolverImplTest, PacUrlTimeoutWithoutFallback) {
  auto entry = CreatePacUrlProxyDictionary("https://wpad.example.test/pac");
  auto& wrapper = CreatePacResolver(entry.get());
  ResolutionFuture result;
  StartGetProxyForUrl(result);
  auto request = wrapper.pac_request();
  ASSERT_TRUE(request);

  FastForwardBy(base::Seconds(30));

  ASSERT_TRUE(result.IsReady());
  EXPECT_FALSE(request);
  ExpectPacFailure(result, net::MacProxyResolutionStatus::kPacScriptFetchFailed,
                   kCFURLErrorTimedOut);
}

TEST_F(MacSystemProxyResolverImplTest, PacJavaScriptTimeoutIsExecutionFailure) {
  auto script = CreatePacJavaScriptProxyDictionary(
      "function FindProxyForURL(url, host) { return 'DIRECT'; }");
  CreatePacResolver(script.get());

  ResolutionFuture result;
  StartGetProxyForUrl(result);
  FastForwardBy(base::Seconds(30));
  ASSERT_TRUE(result.IsReady());

  ExpectPacFailure(result,
                   net::MacProxyResolutionStatus::kPacScriptExecutionFailed,
                   kCFURLErrorTimedOut);
}

TEST_F(MacSystemProxyResolverImplTest, DestroyResolverCancelsPendingPac) {
  auto pac_url = CreatePacUrlProxyDictionary("https://wpad.example.test/pac");
  auto& wrapper = CreatePacResolver(pac_url.get());

  ResolutionFuture result;
  StartGetProxyForUrl(result);
  auto request = wrapper.pac_request();
  ASSERT_TRUE(request);
  ResetResolverImpl();

  EXPECT_FALSE(request);
  EXPECT_FALSE(result.IsReady());
}

// Tests that HTTPS proxy type (proxy applies to HTTPS URLs) works.
TEST_F(MacSystemProxyResolverImplTest, HttpsProxyType) {
  auto mock = std::make_unique<MockMacAPIWrapper>();
  mock->set_copy_proxies_result(CreateEmptyProxySettings());

  auto proxy_dict =
      CreateProxyDictionary(kCFProxyTypeHTTPS, "secure-proxy.test", 443);
  mock->set_copy_proxies_for_url_result(CreateProxyArray({proxy_dict.get()}));
  CreateResolver(std::move(mock));

  GetProxyForUrl(GURL("https://example.com"));

  ASSERT_TRUE(last_status());
  EXPECT_TRUE(last_status()->is_success);
  EXPECT_EQ(last_status()->mac_proxy_status,
            net::MacProxyResolutionStatus::kOk);
  EXPECT_FALSE(last_proxy_list().IsEmpty());
  // kCFProxyTypeHTTPS still maps to SCHEME_HTTP (proxy protocol is HTTP).
  EXPECT_EQ(last_proxy_list().ToDebugString(), "PROXY secure-proxy.test:443");
}

// Tests that a ws:// URL is handled successfully. Note: WebSocket scheme
// rewriting (ws:// -> http://) happens in MacAPIWrapperImpl::CopyProxiesForURL,
// not in the resolver itself. Since we use MockMacAPIWrapper, this test
// verifies the resolver passes the URL through and handles the result
// correctly.
TEST_F(MacSystemProxyResolverImplTest, WebSocketUrlProxyResolution) {
  auto mock = std::make_unique<MockMacAPIWrapper>();
  mock->set_copy_proxies_result(CreateEmptyProxySettings());

  auto proxy_dict = CreateProxyDictionary(kCFProxyTypeHTTP, "proxy.test", 8080);
  mock->set_copy_proxies_for_url_result(CreateProxyArray({proxy_dict.get()}));
  CreateResolver(std::move(mock));

  GetProxyForUrl(GURL("ws://example.com"));

  ASSERT_TRUE(last_status());
  EXPECT_TRUE(last_status()->is_success);
  EXPECT_EQ(last_status()->mac_proxy_status,
            net::MacProxyResolutionStatus::kOk);
  EXPECT_FALSE(last_proxy_list().IsEmpty());
  EXPECT_EQ(last_proxy_list().ToDebugString(), "PROXY proxy.test:8080");
}

// Tests that a wss:// URL is handled successfully.
TEST_F(MacSystemProxyResolverImplTest, SecureWebSocketUrlProxyResolution) {
  auto mock = std::make_unique<MockMacAPIWrapper>();
  mock->set_copy_proxies_result(CreateEmptyProxySettings());

  auto proxy_dict = CreateProxyDictionary(kCFProxyTypeHTTP, "proxy.test", 8080);
  mock->set_copy_proxies_for_url_result(CreateProxyArray({proxy_dict.get()}));
  CreateResolver(std::move(mock));

  GetProxyForUrl(GURL("wss://example.com"));

  ASSERT_TRUE(last_status());
  EXPECT_TRUE(last_status()->is_success);
  EXPECT_EQ(last_status()->mac_proxy_status,
            net::MacProxyResolutionStatus::kOk);
  EXPECT_FALSE(last_proxy_list().IsEmpty());
  EXPECT_EQ(last_proxy_list().ToDebugString(), "PROXY proxy.test:8080");
}

// Tests that the resolver can be created and destroyed without crashing.
TEST_F(MacSystemProxyResolverImplTest, CreateAndDestroy) {
  auto mock = std::make_unique<MockMacAPIWrapper>();
  CreateResolver(std::move(mock));
  ResetResolverImpl();
  // Test passes if no crash occurs.
}

// Tests that the Mojo connection works correctly.
TEST_F(MacSystemProxyResolverImplTest, MojoConnectionWorks) {
  auto mock = std::make_unique<MockMacAPIWrapper>();
  CreateResolver(std::move(mock));

  EXPECT_TRUE(IsResolverBound());
  EXPECT_TRUE(IsResolverConnected());
}

// Tests multiple sequential GetProxyForUrl calls.
TEST_F(MacSystemProxyResolverImplTest, MultipleGetProxyForUrlCalls) {
  auto mock = std::make_unique<MockMacAPIWrapper>();
  mock->set_copy_proxies_result(CreateEmptyProxySettings());

  auto proxy_dict = CreateProxyDictionary(kCFProxyTypeHTTP, "proxy.test", 8080);
  mock->set_copy_proxies_for_url_result(CreateProxyArray({proxy_dict.get()}));
  CreateResolver(std::move(mock));

  GetProxyForUrl(GURL("https://example1.com"));
  ASSERT_TRUE(last_status());
  EXPECT_TRUE(last_status()->is_success);

  GetProxyForUrl(GURL("https://example2.com"));
  ASSERT_TRUE(last_status());
  EXPECT_TRUE(last_status()->is_success);

  GetProxyForUrl(GURL("https://example3.com"));
  ASSERT_TRUE(last_status());
  EXPECT_TRUE(last_status()->is_success);
}

// Tests that disconnecting the remote doesn't crash.
TEST_F(MacSystemProxyResolverImplTest, DisconnectRemote) {
  auto mock = std::make_unique<MockMacAPIWrapper>();
  CreateResolver(std::move(mock));

  ResetResolverRemote();
  // Destructor will clean up. Test passes if no crash occurs.
}

}  // namespace
}  // namespace proxy_resolver_mac

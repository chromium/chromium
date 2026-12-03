// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/test/web_ui_browsertest_util.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/hash/hash.h"
#include "base/logging.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/path_service.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/threading/thread_restrictions.h"
#include "base/types/optional_ref.h"
#include "content/browser/webui/web_ui_impl.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/bindings_policy.h"
#include "content/public/common/content_paths.h"
#include "content/public/common/url_constants.h"
#include "net/base/url_util.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "url/gurl.h"

namespace content {

namespace {

void GetResource(const std::string& id,
                 WebUIDataSource::GotDataCallback callback) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  if (id == "error") {
    std::move(callback).Run(nullptr);
    return;
  }

  base::FilePath path;
  CHECK(base::PathService::Get(content::DIR_TEST_DATA, &path));
  std::string_view id_view(id);
  path = path.AppendASCII(id_view.substr(0, id_view.find('?')));

  scoped_refptr<base::RefCountedString> ref_contents =
      base::MakeRefCounted<base::RefCountedString>();
  CHECK(base::ReadFileToString(path, &ref_contents->as_string()))
      << path.value();
  std::move(callback).Run(std::move(ref_contents));
}

class TestWebUIController : public WebUIController {
 public:
  TestWebUIController(WebUI* web_ui, const GURL& base_url, bool disable_xfo);

  TestWebUIController(const TestWebUIController&) = delete;
  void operator=(const TestWebUIController&) = delete;
};

}  // namespace

TestWebUIController::TestWebUIController(WebUI* web_ui,
                                         const GURL& base_url,
                                         bool disable_xfo)
    : WebUIController(web_ui) {
  WebUIDataSource* data_source = WebUIDataSource::CreateAndAdd(
      web_ui->GetWebContents()->GetBrowserContext(), base_url.GetHost());
  data_source->SetRequestFilter(
      base::BindRepeating([](const std::string& path) { return true; }),
      base::BindRepeating(&GetResource));

  BindingsPolicySet bindings({BindingsPolicyValue::kWebUi});
  bool disable_trusted_types = false;
  bool has_bindings = false;
  bool has_noxfo = false;
  bool has_notrustedtypes = false;
  bool has_child_src = false;
  bool has_requestable_schemes = false;
  bool has_frame_ancestors = false;
  bool has_supported_scheme = false;

  if (base_url.has_query()) {
    for (net::QueryIterator it(base_url); !it.IsAtEnd(); it.Advance()) {
      std::string_view key = it.GetKey();
      if (key == "bindings" && !has_bindings) {
        has_bindings = true;
        int64_t int_value;
        CHECK(base::StringToInt64(it.GetUnescapedValue(), &int_value));
        bindings = BindingsPolicySet::FromEnumBitmask(int_value);
      } else if (key == "noxfo" && !has_noxfo) {
        has_noxfo = true;
        if (it.GetUnescapedValue() == "true") {
          disable_xfo = true;
        }
      } else if (key == "notrustedtypes" && !has_notrustedtypes) {
        has_notrustedtypes = true;
        if (it.GetUnescapedValue() == "true") {
          disable_trusted_types = true;
        }
      } else if (key == "childsrc" && !has_child_src) {
        has_child_src = true;
        data_source->OverrideContentSecurityPolicy(
            network::mojom::CSPDirectiveName::ChildSrc, it.GetUnescapedValue());
      } else if (key == "requestableschemes" && !has_requestable_schemes) {
        has_requestable_schemes = true;
        const std::string& value = it.GetUnescapedValue();
        DCHECK(!value.empty());
        WebUIImpl* web_ui_impl = static_cast<WebUIImpl*>(web_ui);
        for (std::string_view scheme : base::SplitStringPiece(
                 value, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL)) {
          web_ui_impl->AddRequestableScheme(std::string(scheme).c_str());
        }
      } else if (key == "frameancestors" && !has_frame_ancestors) {
        has_frame_ancestors = true;
        for (std::string_view frame_ancestor : base::SplitStringPiece(
                 it.GetUnescapedValue(), ",", base::TRIM_WHITESPACE,
                 base::SPLIT_WANT_ALL)) {
          data_source->AddFrameAncestor(GURL(frame_ancestor));
        }
      } else if (key == "supported_scheme" && !has_supported_scheme) {
        has_supported_scheme = true;
        data_source->SetSupportedScheme(it.GetUnescapedValue());
      }
    }
  }

  web_ui->SetBindings(bindings);
  if (!has_child_src) {
    data_source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::ChildSrc,
        "child-src 'self' chrome://web-ui-subframe/;");
  }
  if (disable_xfo) {
    data_source->DisableDenyXFrameOptions();
  }
  if (disable_trusted_types) {
    data_source->DisableTrustedTypesCSP();
  }
}

TestUntrustedDataSourceHeaders::TestUntrustedDataSourceHeaders() = default;
TestUntrustedDataSourceHeaders::TestUntrustedDataSourceHeaders(
    const TestUntrustedDataSourceHeaders& other) = default;
TestUntrustedDataSourceHeaders::TestUntrustedDataSourceHeaders(
    TestUntrustedDataSourceHeaders&& other) noexcept = default;
TestUntrustedDataSourceHeaders& TestUntrustedDataSourceHeaders::operator=(
    const TestUntrustedDataSourceHeaders& other) = default;
TestUntrustedDataSourceHeaders& TestUntrustedDataSourceHeaders::operator=(
    TestUntrustedDataSourceHeaders&& other) noexcept = default;
TestUntrustedDataSourceHeaders::~TestUntrustedDataSourceHeaders() = default;

void AddUntrustedDataSource(
    BrowserContext* browser_context,
    std::string_view host,
    base::optional_ref<const TestUntrustedDataSourceHeaders> headers) {
  auto* untrusted_data_source = WebUIDataSource::CreateAndAdd(
      browser_context, GetChromeUntrustedUIURL(host).spec());
  untrusted_data_source->SetRequestFilter(
      base::BindRepeating([](const std::string& path) { return true; }),
      base::BindRepeating(&GetResource));
  if (headers.has_value()) {
    if (headers->child_src.has_value()) {
      untrusted_data_source->OverrideContentSecurityPolicy(
          network::mojom::CSPDirectiveName::ChildSrc,
          headers->child_src.value());
    }
    if (headers->script_src.has_value()) {
      untrusted_data_source->OverrideContentSecurityPolicy(
          network::mojom::CSPDirectiveName::ScriptSrc,
          headers->script_src.value());
    }
    if (headers->default_src.has_value()) {
      untrusted_data_source->OverrideContentSecurityPolicy(
          network::mojom::CSPDirectiveName::DefaultSrc,
          headers->default_src.value());
    }
    if (headers->no_trusted_types)
      untrusted_data_source->DisableTrustedTypesCSP();
    if (headers->no_xfo)
      untrusted_data_source->DisableDenyXFrameOptions();
    if (headers->frame_ancestors.has_value()) {
      for (const auto& frame_ancestor : headers->frame_ancestors.value()) {
        untrusted_data_source->AddFrameAncestor(GURL(frame_ancestor));
      }
    }
    if (headers->cross_origin_opener_policy.has_value()) {
      switch (headers->cross_origin_opener_policy.value()) {
        case network::mojom::CrossOriginOpenerPolicyValue::kUnsafeNone:
          break;
        case network::mojom::CrossOriginOpenerPolicyValue::kSameOrigin:
          untrusted_data_source->OverrideCrossOriginOpenerPolicy("same-origin");
          break;
        case network::mojom::CrossOriginOpenerPolicyValue::kSameOriginPlusCoep:
          untrusted_data_source->OverrideCrossOriginOpenerPolicy("same-origin");
          untrusted_data_source->OverrideCrossOriginEmbedderPolicy(
              "require-corp");
          break;
        case network::mojom::CrossOriginOpenerPolicyValue::
            kSameOriginAllowPopups:
        case network::mojom::CrossOriginOpenerPolicyValue::kNoopenerAllowPopups:
          NOTREACHED()
              << "COOP:noopener-allow-popups is not supported in WebUI";
      }
    }
  }
}

// static
GURL GetChromeUntrustedUIURL(std::string_view host_and_path) {
  constexpr std::string_view kScheme(content::kChromeUIUntrustedScheme);
  constexpr std::string_view kSeparator(url::kStandardSchemeSeparator);
  std::string url;
  url.reserve(kScheme.size() + kSeparator.size() + host_and_path.size());
  url.append(kScheme);
  url.append(kSeparator);
  url.append(host_and_path);
  return GURL(url);
}

TestWebUIConfig::TestWebUIConfig(
    std::string_view host,
    std::optional<std::string_view> process_lock_host)
    : WebUIConfig(content::kChromeUIScheme, host, process_lock_host) {}

std::unique_ptr<WebUIController> TestWebUIConfig::CreateWebUIController(
    content::WebUI* web_ui,
    const GURL& url) {
  if (!url.SchemeIs(scheme())) {
    return nullptr;
  }

  return std::make_unique<TestWebUIController>(web_ui, url,
                                               /*disable_xfo=*/true);
}

TestWebUIControllerFactory::TestWebUIControllerFactory()
    : supported_scheme_(kChromeUIScheme) {}

std::unique_ptr<WebUIController>
TestWebUIControllerFactory::CreateWebUIControllerForURL(WebUI* web_ui,
                                                        const GURL& url) {
  if (!url.SchemeIs(supported_scheme_)) {
    return nullptr;
  }

  return std::make_unique<TestWebUIController>(web_ui, url, disable_xfo_);
}

WebUI::TypeID TestWebUIControllerFactory::GetWebUIType(
    BrowserContext* browser_context,
    const GURL& url) {
  if (!url.SchemeIs(supported_scheme_)) {
    return WebUI::kNoWebUI;
  }

  return reinterpret_cast<WebUI::TypeID>(base::FastHash(url.host()));
}

bool TestWebUIControllerFactory::UseWebUIForURL(BrowserContext* browser_context,
                                                const GURL& url) {
  return GetWebUIType(browser_context, url) != WebUI::kNoWebUI;
}

void TestWebUIControllerFactory::SetSupportedScheme(std::string scheme) {
  supported_scheme_ = std::move(scheme);
}

}  // namespace content

// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/webui/webui_util.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "build/build_config.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "crypto/hash.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/webui/resources/grit/webui_resources.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#include "base/enterprise_util.h"
#endif

namespace webui {

namespace {

std::string_view GetScheme(content::WebUIDataSource* source) {
  return base::StartsWith(source->GetSource(),
                          content::kChromeUIUntrustedScheme)
             ? content::kChromeUIUntrustedScheme
             : content::kChromeUIScheme;
}

std::string GetBaseScriptSrc(std::string_view scheme) {
  return base::StrCat(
      {"script-src ", scheme, "://resources ", scheme, "://webui-test 'self'"});
}

}  // namespace

void SetJSModuleDefaults(content::WebUIDataSource* source,
                         bool enable_replace_i18n_in_js) {
  std::string scheme(GetScheme(source));
  // Set the default src to 'self' only. Generally necessary overrides are set
  // below. Additional overrides should generally be added for individual
  // data sources only.
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::DefaultSrc, "default-src 'self';");
  // Allow connecting to chrome://resources for trusted UIs and images from
  // chrome://image, chrome://theme, chrome://favicon2, chrome://resources and
  // data URLs.
  // TODO: Both of these are needed by only a smaller subset of UIs. Should
  // the overrides be moved to those UIs only?
  if (scheme == content::kChromeUIScheme) {
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::ConnectSrc,
        "connect-src chrome://webui-test chrome://resources chrome://theme "
        "'self';");
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::ImgSrc,
        "img-src chrome://resources chrome://theme chrome://image "
        "chrome://favicon2 chrome://app-icon chrome://extension-icon "
        "chrome://fileicon "
#if BUILDFLAG(IS_CHROMEOS)
        "chrome://chromeos-asset chrome://userimage "
#endif
        "blob: data: 'self';");
  }

  // webui-test is required for tests. Scripts from //resources are allowed
  // for all UIs.
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ScriptSrc,
      base::StrCat({GetBaseScriptSrc(scheme), ";"}));
  // Allow loading fonts from //resources.
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::FontSrc,
      base::StringPrintf("font-src %s://resources 'self';", scheme.c_str()));
  // unsafe-inline is required for Polymer and for CSS shims, which
  // require <style> tags directly in the main .html file. Also
  // required by some Lit elements that set style= in HTML.
  // Allow styles to be imported from  //resources and //theme.
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::StyleSrc,
      base::StringPrintf(
          "style-src %s://resources %s://theme 'self' 'unsafe-inline';",
          scheme.c_str(), scheme.c_str()));

  source->UseStringsJs();
  if (enable_replace_i18n_in_js) {
    source->EnableReplaceI18nInJS();
  }
  source->AddResourcePath("test_loader.js", IDR_WEBUI_JS_TEST_LOADER_JS);
  source->AddResourcePath("test_loader_util.js",
                          IDR_WEBUI_JS_TEST_LOADER_UTIL_JS);
  source->AddResourcePath("test_loader.html", IDR_WEBUI_TEST_LOADER_HTML);
}

void SetupWebUIDataSource(content::WebUIDataSource* source,
                          base::span<const ResourcePath> resources,
                          int default_resource,
                          bool enable_replace_i18n_in_js) {
  SetJSModuleDefaults(source, enable_replace_i18n_in_js);
  EnableTrustedTypesCSP(source);
  EnableImportMapCSP(source, base::span_from_ref(default_resource));
  source->AddResourcePaths(resources);
  source->SetDefaultResource(default_resource);
}

// There is another method, ash::EnableTrustedTypesCSP, used by ash-only WebUIs.
// When adding a new policy here, consider whether to add it to that method as
// well, as these methods should remain mostly the same.
void EnableTrustedTypesCSP(content::WebUIDataSource* source) {
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::RequireTrustedTypesFor,
      "require-trusted-types-for 'script';");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::TrustedTypes,
      base::StrCat({kDefaultTrustedTypesPolicies, ";"}));
}

std::optional<std::string> GetImportMapCSPHash(int html_resource_id) {
  std::string html =
      ui::ResourceBundle::GetSharedInstance().LoadDataResourceString(
          html_resource_id);
  static constexpr std::string_view kStartTag = "<script type=\"importmap\">";
  static constexpr std::string_view kEndTag = "</script>";
  size_t start = html.find(kStartTag);
  if (start == std::string::npos) {
    return std::nullopt;
  }
  start += kStartTag.size();
  size_t end = html.find(kEndTag, start);
  CHECK_NE(end, std::string::npos);

  std::string_view script_content =
      std::string_view(html).substr(start, end - start);
  return base::StrCat({"'sha256-",
                       base::Base64Encode(crypto::hash::Sha256(script_content)),
                       "'"});
}

void EnableImportMapCSP(content::WebUIDataSource* source,
                        base::span<const int> html_resource_ids) {
  std::vector<std::string> hashes;
  for (int id : html_resource_ids) {
    if (std::optional<std::string> hash = GetImportMapCSPHash(id);
        hash.has_value() && !std::ranges::contains(hashes, *hash)) {
      hashes.push_back(std::move(*hash));
    }
  }
  if (hashes.empty()) {
    return;
  }

  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ScriptSrc,
      base::StrCat({GetBaseScriptSrc(GetScheme(source)), " ",
                    base::JoinString(hashes, " "), ";"}));
}

void AddLocalizedString(content::WebUIDataSource* source,
                        const std::string& message,
                        int id) {
  std::u16string str = l10n_util::GetStringUTF16(id);
  std::erase(str, '&');
  source->AddString(message, str);
}

}  // namespace webui

// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/renderer/local_resource_url_loader_factory.h"

#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/types/expected.h"
#include "content/common/features.h"
#include "content/common/web_ui_loading_util.h"
#include "content/public/common/content_client.h"
#include "content/public/common/url_constants.h"
#include "content/public/common/url_utils.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/base/mime_util.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/socket/socket.h"
#include "services/network/public/cpp/parsed_headers.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/mojom/loader/local_resource_loader_config.mojom.h"
#include "ui/base/template_expressions.h"
#include "ui/base/webui/jstemplate_builder.h"
#include "url/origin.h"

namespace content {

namespace {

// Returns true for static `.pak` MIME types safe to reuse from Blink's
// `MemoryCache` across same-origin WebUI documents sharing a renderer. Callers
// separately ensure the response is a range-free, unmodified `resource_id`.
// - HTML (also `GetMimeType()`'s unknown-extension fallback) and standalone CSS
//   stay uncached; modern WebUI CSS modules compile to `.css.js` and are
//   covered under `text/javascript`, while standalone `.css` files often carry
//   `$i18n{...}` substitutions.
// - Fonts match three forms: `.woff` (`application/font-woff`), `.woff2`
//   (`application/font-woff2`), and platform-DB `font/*` types.
bool IsCacheableStaticMimeType(std::string_view mime_type) {
  return mime_type == "text/javascript" || mime_type == "application/wasm" ||
         mime_type == "application/font-woff" ||
         mime_type == "application/font-woff2" ||
         mime_type.starts_with("image/") || mime_type.starts_with("font/");
}

// Removes `Cache-Control` for cacheable static `.pak` resources when
// `kContentStartupOptimizations` and `kWebUICacheStaticResources` are enabled.
// `no-cache` is the only directive `URLDataManagerBackend::GetHeaders()` sets
// on WebUI source headers, and `ParsedHeaders` does not parse `Cache-Control`,
// so mutating `headers` after `PopulateParsedHeaders()` is safe. Called only
// after confirming the request is range-free and unmodified so ineligible
// requests do not activate the Finch trial.
void MaybeAllowCaching(net::HttpResponseHeaders& headers,
                       const blink::mojom::LocalResourceSourcePtr& source,
                       std::string_view mime_type) {
  if (source->allow_static_resource_caching &&
      IsCacheableStaticMimeType(mime_type) &&
      base::FeatureList::IsEnabled(features::kContentStartupOptimizations) &&
      features::kWebUICacheStaticResources.Get()) {
    headers.RemoveHeader(net::HttpRequestHeaders::kCacheControl);
  }
}

std::map<url::Origin, LocalResourceURLLoaderFactory::Source>
ConvertConfigToSourcesMap(blink::mojom::LocalResourceLoaderConfigPtr config) {
  std::map<url::Origin, LocalResourceURLLoaderFactory::Source> sources;
  // TODO(https://crbug.com/384765582) This manual copy is only necessary
  // because ui::ReplaceTemplateExpressions uses an unconventional map type.
  // Remove this when that is fixed.
  for (auto& [origin, mojo_source] : config->sources) {
    std::map<std::string, std::string> replacement_strings(
        mojo_source->replacement_strings.begin(),
        mojo_source->replacement_strings.end());
    // Since we're iterating over a base::flat_map, the keys are already sorted
    // and unique, so we can use end() as a hint for efficient insertion.
    sources.try_emplace(sources.end(), std::move(origin),
                        std::move(mojo_source), std::move(replacement_strings));
  }
  return sources;
}

// Returns a Web UI resource path from the given URL, which is the URL path
// (without the leading slash) with the canonicalized query appended (if any).
std::string GetWebUIResourcePath(const GURL& url) {
  std::string path = std::string(url.path().substr(1));
  std::string canonical_query = GetCanonicalQuery(url);
  if (!canonical_query.empty()) {
    base::StrAppend(&path, {"?", canonical_query});
  }
  return path;
}

// Returns the mime type of the given URL. If the mime type cannot be
// determined, returns "text/html".
std::string GetMimeType(const GURL& url) {
  const std::string filename = url.ExtractFileName();
  // Match `WebUIDataSourceImpl::GetMimeType()` deterministically, since `net`'s
  // built-in MIME table omits `.woff2` and platform MIME DBs vary.
  if (base::EndsWith(filename, ".woff2",
                     base::CompareCase::INSENSITIVE_ASCII)) {
    return "application/font-woff2";
  }
  std::string mime_type;
  if (net::GetMimeTypeFromFile(base::FilePath::FromASCII(filename),
                               &mime_type)) {
    return mime_type;
  }
  return "text/html";
}

// Returns the content of the response for `path` in `source` if found.
// Note: This only searches for `response_body`, not `resource_id`.
std::optional<std::string_view> FindResponseInSource(
    const LocalResourceURLLoaderFactory::Source& source,
    std::string_view path) {
  if (auto it = source.source->path_to_resource_map.find(std::string(path));
      it != source.source->path_to_resource_map.end()) {
    if (it->second->is_response_body()) {
      return it->second->get_response_body();
    }
  }
  return std::nullopt;
}

// Searches for a response in `sources`.
// Checks the source corresponding to `origin` for `url.path()`. Returns the
// response content and headers if found.
// Note: This only searches for `response_body`, not `resource_id`.
std::optional<std::pair<std::string_view, std::string_view>> FindResponse(
    const std::map<url::Origin, LocalResourceURLLoaderFactory::Source>& sources,
    const url::Origin& origin,
    const GURL& url) {
  // Check if the source corresponding to `origin` has the URL path in its
  // path_to_response_map.
  if (auto it = sources.find(origin); it != sources.end()) {
    std::string path_key = GetWebUIResourcePath(url);
    if (auto response_opt = FindResponseInSource(it->second, path_key)) {
      return std::make_pair(*response_opt,
                            std::string_view(it->second.source->headers));
    }
  }
  return std::nullopt;
}

// Sends a response with the given `content`, `headers_str`, and `mime_type` to
// `client`.
void SendResponse(mojo::PendingRemote<network::mojom::URLLoaderClient> client,
                  std::string_view content,
                  std::string_view headers_str,
                  std::string_view mime_type) {
  auto url_response_head = network::mojom::URLResponseHead::New();
  url_response_head->mime_type = std::string(mime_type);
  scoped_refptr<net::HttpResponseHeaders> headers =
      base::MakeRefCounted<net::HttpResponseHeaders>(std::string(headers_str));
  headers->SetHeader(net::HttpRequestHeaders::kContentType,
                     url_response_head->mime_type);
  url_response_head->headers = headers;
  auto now_time = base::Time::Now();
  auto now_ticks = base::TimeTicks::Now();
  url_response_head->request_time = now_time;
  url_response_head->request_start = now_ticks;
  url_response_head->load_timing.request_start_time = now_time;
  url_response_head->load_timing.request_start = now_ticks;

  scoped_refptr<base::RefCountedString> bytes =
      base::MakeRefCounted<base::RefCountedString>(std::string(content));

  webui::SendData(std::move(url_response_head), std::move(client), std::nullopt,
                  bytes);
}

// Returns whether template expressions in a resource with `mime_type` should be
// replaced with `replacement_strings`.
bool ShouldReplaceStrings(
    const blink::mojom::LocalResourceSourcePtr& source,
    const std::map<std::string, std::string>& replacement_strings,
    std::string_view mime_type) {
  return !replacement_strings.empty() &&
         (mime_type == "text/html" || mime_type == "text/css" ||
          (source->should_replace_i18n_in_js &&
           mime_type == "text/javascript"));
}

// Returns the bytes of the resource with the given `value`.
// This function assumes that the resource value is a resource ID.
scoped_refptr<base::RefCountedMemory> GetResourceBytes(
    const blink::mojom::LocalResourceValuePtr& value) {
  // response body must be handled by `FindResponse()`.
  CHECK(value->is_resource_id());
  int resource_id = value->get_resource_id();
  return GetContentClient()->GetDataResourceBytes(resource_id);
}

struct LoadedResource {
  scoped_refptr<base::RefCountedMemory> bytes;
  // True only when `bytes` came from a `.pak` resource ID and was not modified
  // by template substitution.
  bool is_unmodified_bundled = false;
};

// Loads the resource bytes for `url` from `source`, applying template
// replacements when applicable. `CanServe()` must have been called for `url`.
// Sets `is_unmodified_bundled` to true only for `.pak` resource IDs that are
// returned byte-for-byte; when template substitution runs, checks byte equality
// only if `check_unmodified` is true (failing closed to false otherwise).
LoadedResource LoadResource(
    const GURL& url,
    const blink::mojom::LocalResourceSourcePtr& source,
    const std::map<std::string, std::string>& replacement_strings,
    const std::string& mime_type,
    bool check_unmodified) {
  // Get resource.
  std::string path_key = GetWebUIResourcePath(url);
  auto resource_it = source->path_to_resource_map.find(path_key);
  // CanServe should have been called before this point, which would have
  // confirmed that there exists a resource corresponding to the URL path.
  if (resource_it == source->path_to_resource_map.end()) {
    SCOPED_CRASH_KEY_STRING256("Bug470579309", "url", url.spec());
    SCOPED_CRASH_KEY_STRING256("Bug470579309", "path", path_key);
    SCOPED_CRASH_KEY_NUMBER("Bug470579309", "resource_map_size",
                            source->path_to_resource_map.size());
    NOTREACHED();
  }
  if (resource_it->second->is_response_body()) {
    // The resource is a direct response. Note that this should already be
    // handled earlier for callers from `GetResourceAndRespond()`, so this path
    // is only for direct callers of `GetResource()`.
    return {base::MakeRefCounted<base::RefCountedString>(
                resource_it->second->get_response_body()),
            false};
  }

  // Load bytes using a resource ID.
  scoped_refptr<base::RefCountedMemory> raw_bytes =
      GetResourceBytes(resource_it->second);
  // CanServe should have been called before this point, which would have
  // confirmed that the ResourceBundle will return non-null for the given
  // resource ID.
  CHECK(raw_bytes);
  std::string_view bytes(base::as_string_view(*raw_bytes));

  if (ShouldReplaceStrings(source, replacement_strings, mime_type)) {
    std::string replaced_string;
    if (mime_type == "text/javascript") {
      CHECK(ui::ReplaceTemplateExpressionsInJS(bytes, replacement_strings,
                                               &replaced_string));
    } else {
      replaced_string =
          ui::ReplaceTemplateExpressions(bytes, replacement_strings);
    }
    const bool unmodified = check_unmodified && replaced_string == bytes;
    return {base::MakeRefCounted<base::RefCountedString>(
                std::move(replaced_string)),
            unmodified};
  }

  return {std::move(raw_bytes), true};
}

}  // namespace

LocalResourceURLLoaderFactory::Source::Source(
    blink::mojom::LocalResourceSourcePtr source,
    std::map<std::string, std::string> replacement_strings)
    : source(std::move(source)),
      replacement_strings(std::move(replacement_strings)) {}

LocalResourceURLLoaderFactory::Source::Source(Source&& other) = default;
LocalResourceURLLoaderFactory::Source&
LocalResourceURLLoaderFactory::Source::operator=(Source&& other) = default;

LocalResourceURLLoaderFactory::Source::~Source() = default;

LocalResourceURLLoaderFactory::LocalResourceURLLoaderFactory(
    blink::mojom::LocalResourceLoaderConfigPtr config,
    mojo::PendingRemote<network::mojom::URLLoaderFactory> fallback)
    : sources_(base::MakeRefCounted<
               base::RefCountedData<std::map<url::Origin, Source>>>(
          ConvertConfigToSourcesMap(std::move(config)))),
      fallback_(std::move(fallback)) {}

LocalResourceURLLoaderFactory::~LocalResourceURLLoaderFactory() = default;

bool LocalResourceURLLoaderFactory::CanServe(
    const network::ResourceRequest& request) const {
  const url::Origin origin = url::Origin::Create(request.url);

  // Check if we have a direct response for this URL.
  // This may include strings.m.js or chrome://theme/colors.css, depending on
  // how the source is configured in browser.
  if (FindResponse(sources_->data, origin, request.url).has_value()) {
    return true;
  }

  auto it = sources_->data.find(origin);
  if (it == sources_->data.end()) {
    return false;
  }

  // Get the resource ID corresponding to the URL path.
  const blink::mojom::LocalResourceSourcePtr& source = it->second.source;
  std::string path_key = GetWebUIResourcePath(request.url);
  auto resource_it = source->path_to_resource_map.find(path_key);
  // The path-to-ID map may not have an entry for the given path. This can
  // happen for resources that are generated on-the-fly in the browser process.
  // Example: chrome://my-webui/strings.m.js
  if (resource_it == source->path_to_resource_map.end()) {
    return false;
  }

  // If the resource value is a response body, it should have been handled by
  // FindResponse() above.
  CHECK(resource_it->second->is_resource_id());
  int resource_id = resource_it->second->get_resource_id();

  // Return true if the in-process ResourceBundle has the resource for this ID.
  return GetContentClient()->HasDataResource(resource_id);
}

void LocalResourceURLLoaderFactory::CreateLoaderAndStart(
    mojo::PendingReceiver<network::mojom::URLLoader> loader,
    int32_t request_id,
    uint32_t options,
    const network::ResourceRequest& request,
    mojo::PendingRemote<network::mojom::URLLoaderClient> client,
    const net::MutableNetworkTrafficAnnotationTag& traffic_annotation) {
  CHECK(fallback_);
  if (!CanServe(request)) {
    fallback_->CreateLoaderAndStart(std::move(loader), request_id, options,
                                    request, std::move(client),
                                    traffic_annotation);
    return;
  }
  // Only the "chrome" scheme is supported.
  CHECK(request.url.GetScheme() == kChromeUIScheme);
  // Parallelize calls to GetResourceAndRespond across multiple threads.
  // Needs to be posted to a SequencedTaskRunner as Mojo requires a
  // SequencedTaskRunner::CurrentDefaultHandle in scope.
  base::ThreadPool::CreateSequencedTaskRunner(
      {base::TaskPriority::USER_BLOCKING, base::MayBlock(),
       base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN})
      ->PostTask(FROM_HERE, base::BindOnce(GetResourceAndRespond, sources_,
                                           request, std::move(client)));
}

void LocalResourceURLLoaderFactory::Clone(
    mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver) {
  receivers_.Add(this, std::move(receiver));
}

// static
void LocalResourceURLLoaderFactory::GetResourceAndRespond(
    const scoped_refptr<base::RefCountedData<std::map<url::Origin, Source>>>
        sources,
    const network::ResourceRequest& request,
    mojo::PendingRemote<network::mojom::URLLoaderClient> client) {
  const url::Origin origin = url::Origin::Create(request.url);

  // Check if we have a direct response for this URL.
  if (auto match = FindResponse(sources->data, origin, request.url)) {
    SendResponse(std::move(client), match->first, match->second,
                 GetMimeType(request.url));
    return;
  }

  auto it = sources->data.find(origin);
  CHECK(it != sources->data.end());

  const blink::mojom::LocalResourceSourcePtr& source = it->second.source;
  const std::map<std::string, std::string>& replacement_strings =
      it->second.replacement_strings;

  // Mime type.
  auto url_response_head = network::mojom::URLResponseHead::New();
  url_response_head->mime_type = GetMimeType(request.url);
  std::string mime_type = url_response_head->mime_type;

  // Other headers.
  scoped_refptr<net::HttpResponseHeaders> headers =
      base::MakeRefCounted<net::HttpResponseHeaders>(source->headers);
  headers->SetHeader(net::HttpRequestHeaders::kContentType, mime_type);
  url_response_head->headers = headers;
  url_response_head->parsed_headers = network::PopulateParsedHeaders(
      url_response_head->headers.get(), request.url);
  auto now_time = base::Time::Now();
  auto now_ticks = base::TimeTicks::Now();
  url_response_head->request_time = now_time;
  url_response_head->request_start = now_ticks;
  url_response_head->load_timing.request_start_time = now_time;
  url_response_head->load_timing.request_start = now_ticks;

  // Handle Range header if request.
  std::optional<net::HttpByteRange> maybe_range = std::nullopt;
  base::expected<net::HttpByteRange, webui::GetRequestedRangeError>
      range_or_error = webui::GetRequestedRange(request.headers);
  // Errors (aside from 'no Range header') should be surfaced to the client.
  if (!range_or_error.has_value() &&
      range_or_error.error() != webui::GetRequestedRangeError::kNoRanges) {
    webui::CallOnError(std::move(client),
                       net::ERR_REQUEST_RANGE_NOT_SATISFIABLE);
    return;
  }

  if (range_or_error.has_value()) {
    maybe_range = range_or_error.value();
  }

  // Resources that are sent unmodified can be decompressed directly into the
  // response's data pipe.
  if (!maybe_range &&
      !ShouldReplaceStrings(source, replacement_strings, mime_type)) {
    auto resource_it =
        source->path_to_resource_map.find(GetWebUIResourcePath(request.url));
    // Response bodies were handled by FindResponse() above. Missing paths fall
    // through so that LoadResource() reports them.
    if (resource_it != source->path_to_resource_map.end()) {
      MaybeAllowCaching(*headers, source, mime_type);
      webui::SendDataResource(std::move(url_response_head), std::move(client),
                              resource_it->second->get_resource_id());
      return;
    }
  }

  // Modern WebUIs call `webui::SetupWebUIDataSource()`, which enables
  // `$i18n{...}` replacement in JS. Unmodified bundled JS still qualifies for
  // caching here.
  const bool may_cache = source->allow_static_resource_caching &&
                         !maybe_range && IsCacheableStaticMimeType(mime_type);
  LoadedResource loaded =
      LoadResource(request.url, source, replacement_strings, mime_type,
                   /*check_unmodified=*/may_cache);
  if (may_cache && loaded.is_unmodified_bundled) {
    MaybeAllowCaching(*headers, source, mime_type);
  }
  webui::SendData(std::move(url_response_head), std::move(client), maybe_range,
                  std::move(loaded.bytes));
}

// static
scoped_refptr<base::RefCountedMemory>
LocalResourceURLLoaderFactory::GetResource(
    const GURL& url,
    const blink::mojom::LocalResourceSourcePtr& source,
    const std::map<std::string, std::string>& replacement_strings,
    const std::string& mime_type) {
  return LoadResource(url, source, replacement_strings, mime_type,
                      /*check_unmodified=*/false)
      .bytes;
}

}  // namespace content

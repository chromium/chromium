// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/logo/logo_bridge.h"

#include <jni.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_provider_logos/logo_service_factory.h"
#include "components/search_provider_logos/google_logo_api.h"
#include "components/search_provider_logos/logo_observer.h"
#include "components/search_provider_logos/logo_service.h"
#include "content/public/browser/storage_partition.h"
#include "net/base/net_errors.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/android/java_bitmap.h"
#include "url/gurl.h"
#include "url/url_constants.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/ui/android/logo/jni_headers/LogoBridge_jni.h"

using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace {

// Maximum response size for /async/ddllog JSON payloads (1 MiB).
constexpr size_t kMaxDownloadBytes = 1024 * 1024;

std::optional<std::string> ValidUrlToOptionalSpec(const GURL& url) {
  return url.is_valid() ? std::make_optional(url.spec()) : std::nullopt;
}

// Creates a non-retrying loader for doodle logging pings. Uses default
// credentials so logs can be attributed to the user.
// TODO(crbug.com/184090721): Consider sharing doodle logging fetch logic with
// Desktop's `NewTabPageHandler::Fetch()` in components/search_provider_logos/
// once Desktop's loader lifetime is aligned.
std::unique_ptr<network::SimpleURLLoader> CreateDoodleLogLoader(
    const GURL& url,
    const net::NetworkTrafficAnnotationTag& traffic_annotation) {
  auto request = std::make_unique<network::ResourceRequest>();
  request->url = url;
  std::unique_ptr<network::SimpleURLLoader> loader =
      network::SimpleURLLoader::Create(std::move(request), traffic_annotation);
  loader->SetRetryOptions(0, network::SimpleURLLoader::RETRY_NEVER);
  return loader;
}

void InvokeJavaImpressionCallback(
    jni_zero::ScopedJavaGlobalRef<jobject> j_callback,
    std::optional<std::string> target_url_params,
    std::optional<std::string> interaction_log_url) {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_ImpressionCallback_onImpressionRecorded(
      env, j_callback, target_url_params, interaction_log_url);
}

// Parses the /async/ddllog response and forwards results to `callback`. Skips
// `callback` if `logo_bridge` was destroyed while the request was in flight.
void OnImpressionLogComplete(
    base::WeakPtr<LogoBridge> logo_bridge,
    GURL log_url,
    base::OnceCallback<void(std::optional<std::string>,
                            std::optional<std::string>)> callback,
    std::unique_ptr<network::SimpleURLLoader> loader,
    std::optional<std::string> body) {
  if (!logo_bridge) {
    return;
  }

  std::optional<std::string> target_url_params;
  std::optional<std::string> interaction_log_url;

  // `SimpleURLLoader` rejects non-2xx HTTP responses by default, so `net::OK`
  // with a body guarantees a 2xx response.
  if (loader->NetError() == net::OK && body.has_value()) {
    std::optional<search_provider_logos::DoodleLogResponse> parsed =
        search_provider_logos::ParseDoodleLogResponse(
            log_url.GetWithEmptyPath(), *body);
    if (parsed) {
      target_url_params = std::move(parsed->target_url_params);
      if (parsed->interaction_log_url) {
        interaction_log_url =
            ValidUrlToOptionalSpec(*parsed->interaction_log_url);
      }
    }
  }

  std::move(callback).Run(std::move(target_url_params),
                          std::move(interaction_log_url));
}

// Converts a C++ Logo to a Java Logo.
ScopedJavaLocalRef<jobject> JNI_LogoBridge_ConvertLogoToJavaObject(
    JNIEnv* env,
    const search_provider_logos::Logo* logo) {
  if (!logo) {
    return nullptr;
  }

  return Java_LogoBridge_createLogo(
      env, logo->image, logo->dark_image,
      ValidUrlToOptionalSpec(logo->metadata.on_click_url),
      logo->metadata.alt_text.empty()
          ? std::nullopt
          : std::make_optional(logo->metadata.alt_text),
      ValidUrlToOptionalSpec(logo->metadata.animated_url),
      ValidUrlToOptionalSpec(logo->metadata.dark_animated_url),
      ValidUrlToOptionalSpec(logo->metadata.log_url),
      ValidUrlToOptionalSpec(logo->metadata.dark_log_url),
      ValidUrlToOptionalSpec(logo->metadata.cta_log_url),
      ValidUrlToOptionalSpec(logo->metadata.dark_cta_log_url));
}

class LogoObserverAndroid : public search_provider_logos::LogoObserver {
 public:
  LogoObserverAndroid(base::WeakPtr<LogoBridge> logo_bridge,
                      JNIEnv* env,
                      const jni_zero::JavaRef<jobject>& j_logo_observer)
      : logo_bridge_(logo_bridge) {
    j_logo_observer_.Reset(env, j_logo_observer);
  }

  LogoObserverAndroid(const LogoObserverAndroid&) = delete;
  LogoObserverAndroid& operator=(const LogoObserverAndroid&) = delete;

  ~LogoObserverAndroid() override = default;

  // seach_provider_logos::LogoObserver:
  void OnLogoAvailable(const search_provider_logos::Logo* logo,
                       bool from_cache) override {
    if (!logo_bridge_) {
      return;
    }

    JNIEnv* env = base::android::AttachCurrentThread();
    ScopedJavaLocalRef<jobject> j_logo =
        JNI_LogoBridge_ConvertLogoToJavaObject(env, logo);
    Java_LogoObserver_onLogoAvailable(env, j_logo_observer_, j_logo,
                                      from_cache);
  }

  void OnObserverRemoved() override { delete this; }

 private:
  // The associated LogoBridge. We won't call back to Java if the LogoBridge has
  // been destroyed.
  base::WeakPtr<LogoBridge> logo_bridge_;

  jni_zero::ScopedJavaGlobalRef<jobject> j_logo_observer_;
};

}  // namespace

static jni_zero::JniUniquePtr<LogoBridge> JNI_LogoBridge_Init(
    Profile* profile) {
  return jni_zero::MakeUnique<LogoBridge>(profile);
}

LogoBridge::LogoBridge(Profile* profile)
    : url_loader_factory_(profile->GetURLLoaderFactory()),
      logo_service_(nullptr) {
  CHECK(profile, base::NotFatalUntil::M162);

  logo_service_ = LogoServiceFactory::GetForProfile(profile);
}

LogoBridge::~LogoBridge() = default;

void LogoBridge::GetCurrentLogo(JNIEnv* env,
                                const JavaRef<jobject>& j_logo_observer) {
  // |observer| is deleted in LogoObserverAndroid::OnObserverRemoved().
  LogoObserverAndroid* observer = new LogoObserverAndroid(
      weak_ptr_factory_.GetWeakPtr(), env, j_logo_observer);
  logo_service_->GetLogo(observer);
}

void LogoBridge::RecordImpression(JNIEnv* env,
                                  std::string_view log_url,
                                  const JavaRef<jobject>& j_callback) {
  CHECK(j_callback);
  RecordImpressionInternal(
      log_url,
      base::BindOnce(&InvokeJavaImpressionCallback,
                     jni_zero::ScopedJavaGlobalRef<jobject>(env, j_callback)));
}

void LogoBridge::RecordImpressionInternal(std::string_view log_url,
                                          ImpressionCallback callback) {
  CHECK(callback);
  GURL url(log_url);
  if (!url.is_valid() || !url.SchemeIs(url::kHttpsScheme)) {
    return;
  }

  net::NetworkTrafficAnnotationTag traffic_annotation =
      net::DefineNetworkTrafficAnnotation("doodle_impression_android", R"(
        semantics {
          sender: "Logo impression logger"
          description: "Ping to record that a doodle was shown."
          trigger: "A doodle is shown on the new tab page."
          data:
            "URL for logging impressions, provided by the server, and user "
            "cookies to attribute doodle impression logs."
          destination: GOOGLE_OWNED_SERVICE
          legacy_api_url: "https://www.google.com/async/ddllog"
          internal {
            contacts {
              email: "clank-start@google.com"
            }
          }
          user_data {
            type: USAGE_AND_PERFORMANCE_METRICS
          }
          last_reviewed: "2026-12-15"
        }
        policy {
          cookies_allowed: YES
          cookies_store: "user"
          setting:
            "Users can control this feature via selecting a non-Google default "
            "search engine in Chrome settings under 'Search Engine'."
          chrome_policy {
            DefaultSearchProviderEnabled {
              policy_options {mode: MANDATORY}
              DefaultSearchProviderEnabled: false
            }
          }
        })");

  std::unique_ptr<network::SimpleURLLoader> loader =
      CreateDoodleLogLoader(url, traffic_annotation);
  network::SimpleURLLoader* loader_ptr = loader.get();
  // Keep the loader alive in the callback so the ping finishes even if
  // `LogoBridge` is destroyed.
  loader_ptr->DownloadToString(
      url_loader_factory_.get(),
      base::BindOnce(&OnImpressionLogComplete, weak_ptr_factory_.GetWeakPtr(),
                     std::move(url), std::move(callback), std::move(loader)),
      kMaxDownloadBytes);
}

DEFINE_JNI(LogoBridge)

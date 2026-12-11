// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromecast/browser/metrics/metrics_helper_impl.h"

#include <cstddef>
#include <string_view>

#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "chromecast/base/metrics/cast_metrics_helper.h"

namespace chromecast {
namespace metrics {

namespace {

constexpr size_t kMaxAppIdLength = 256;

std::string_view RendererFeatureUseToEventName(
    mojom::RendererFeatureUse feature) {
  switch (feature) {
    case mojom::RendererFeatureUse::kActiveInsecureContent:
      return "Cast.Platform.RendererFeatureUse.ActiveInsecureContent";
    case mojom::RendererFeatureUse::kPassiveInsecureContent:
      return "Cast.Platform.RendererFeatureUse.PassiveInsecureContent";
    case mojom::RendererFeatureUse::kDisableAutoUpgradeMixedContent:
      return "Cast.Platform.RendererFeatureUse.DisableAutoUpgradeMixedContent";
  }
  NOTREACHED();
}

}  // namespace

MetricsHelperImpl::MetricsHelperImpl() = default;
MetricsHelperImpl::~MetricsHelperImpl() = default;

void MetricsHelperImpl::AddReceiver(
    mojo::PendingReceiver<mojom::MetricsHelper> receiver) {
  receivers_.Add(this, std::move(receiver));
}

void MetricsHelperImpl::RecordRendererFeatureUse(
    const std::string& app_id,
    mojom::RendererFeatureUse feature) {
  if (app_id.size() > kMaxAppIdLength || !base::IsStringUTF8(app_id)) {
    receivers_.ReportBadMessage("Invalid app_id");
    return;
  }
  CastMetricsHelper::GetInstance()->RecordApplicationEvent(
      app_id, /*session_id=*/"", /*sdk_version=*/"",
      std::string(RendererFeatureUseToEventName(feature)));
}

}  // namespace metrics
}  // namespace chromecast

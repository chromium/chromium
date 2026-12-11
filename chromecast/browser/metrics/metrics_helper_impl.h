// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMECAST_BROWSER_METRICS_METRICS_HELPER_IMPL_H_
#define CHROMECAST_BROWSER_METRICS_METRICS_HELPER_IMPL_H_

#include <string>

#include "chromecast/common/mojom/metrics_helper.mojom.h"
#include "mojo/public/cpp/bindings/receiver_set.h"

namespace chromecast {
namespace metrics {

class MetricsHelperImpl : public mojom::MetricsHelper {
 public:
  MetricsHelperImpl();
  MetricsHelperImpl(const MetricsHelperImpl&) = delete;
  MetricsHelperImpl& operator=(const MetricsHelperImpl&) = delete;
  ~MetricsHelperImpl() override;

  void AddReceiver(mojo::PendingReceiver<mojom::MetricsHelper> receiver);

 private:
  // chromecast::metrics::mojom::MetricsHelper implementation.
  void RecordRendererFeatureUse(const std::string& app_id,
                                mojom::RendererFeatureUse feature) override;

  mojo::ReceiverSet<mojom::MetricsHelper> receivers_;
};

}  // namespace metrics
}  // namespace chromecast

#endif  // CHROMECAST_BROWSER_METRICS_METRICS_HELPER_IMPL_H_

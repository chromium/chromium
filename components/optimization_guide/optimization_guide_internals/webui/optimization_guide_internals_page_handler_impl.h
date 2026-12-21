// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_OPTIMIZATION_GUIDE_INTERNALS_WEBUI_OPTIMIZATION_GUIDE_INTERNALS_PAGE_HANDLER_IMPL_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_OPTIMIZATION_GUIDE_INTERNALS_WEBUI_OPTIMIZATION_GUIDE_INTERNALS_PAGE_HANDLER_IMPL_H_

#include <memory>
#include <string>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/scoped_observation.h"
#include "components/optimization_guide/core/optimization_guide_logger.h"
#include "components/optimization_guide/optimization_guide_internals/webui/optimization_guide_internals.mojom.h"
#include "mojo/public/cpp/bindings/remote.h"

// Handler for the internals page to receive and forward the log messages.
class OptimizationGuideInternalsPageHandlerImpl
    : public OptimizationGuideLogger::Observer {
 public:
  // `profile_logger` is the profile-scoped logger owned by the profile's
  // OptimizationGuideKeyedService. `global_logger` is optionally the
  // process-global logger (`OptimizationGuideLogger::GetInstance()`) for
  // non-profile-scoped components such as PredictionManager.
  // `allow_global_logs_callback` gates observing and forwarding messages from
  // `global_logger` (e.g., disabled during ChromeOS multi-sign-in).
  OptimizationGuideInternalsPageHandlerImpl(
      mojo::PendingRemote<optimization_guide_internals::mojom::Page> page,
      OptimizationGuideLogger* profile_logger,
      OptimizationGuideLogger* global_logger = nullptr,
      base::RepeatingCallback<bool()> allow_global_logs_callback =
          base::NullCallback());
  ~OptimizationGuideInternalsPageHandlerImpl() override;

  OptimizationGuideInternalsPageHandlerImpl(
      const OptimizationGuideInternalsPageHandlerImpl&) = delete;
  OptimizationGuideInternalsPageHandlerImpl& operator=(
      const OptimizationGuideInternalsPageHandlerImpl&) = delete;

 private:
  class GlobalLoggerObserver;

  // optimization_guide::OptimizationGuideLogger::Observer overrides.
  void OnLogMessageAdded(base::Time event_time,
                         optimization_guide_common::mojom::LogSource log_source,
                         const std::string& source_file,
                         int source_line,
                         const std::string& message) override;

  mojo::Remote<optimization_guide_internals::mojom::Page> page_;

  // Observes the profile-scoped logger owned by the optimization guide keyed
  // service, which is guaranteed to outlive `this` (owned by
  // RenderFrameHostImpl::WebUIImpl).
  base::ScopedObservation<OptimizationGuideLogger,
                          OptimizationGuideLogger::Observer>
      profile_logger_observation_{this};

  // Optionally observes the process-global logger when permitted by
  // `allow_global_logs_callback`.
  std::unique_ptr<GlobalLoggerObserver> global_logger_observer_;
};

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_OPTIMIZATION_GUIDE_INTERNALS_WEBUI_OPTIMIZATION_GUIDE_INTERNALS_PAGE_HANDLER_IMPL_H_

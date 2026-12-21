// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/optimization_guide_internals/webui/optimization_guide_internals_page_handler_impl.h"

#include <utility>

#include "base/check.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"

class OptimizationGuideInternalsPageHandlerImpl::GlobalLoggerObserver
    : public OptimizationGuideLogger::Observer {
 public:
  GlobalLoggerObserver(
      OptimizationGuideInternalsPageHandlerImpl* handler,
      OptimizationGuideLogger* global_logger,
      base::RepeatingCallback<bool()> allow_global_logs_callback)
      : handler_(handler),
        allow_global_logs_callback_(std::move(allow_global_logs_callback)) {
    CHECK(allow_global_logs_callback_);
    observation_.Observe(global_logger);
  }

  ~GlobalLoggerObserver() override = default;

  GlobalLoggerObserver(const GlobalLoggerObserver&) = delete;
  GlobalLoggerObserver& operator=(const GlobalLoggerObserver&) = delete;

 private:
  void OnLogMessageAdded(base::Time event_time,
                         optimization_guide_common::mojom::LogSource log_source,
                         const std::string& source_file,
                         int source_line,
                         const std::string& message) override {
    if (!allow_global_logs_callback_.Run()) {
      observation_.Reset();
      return;
    }
    handler_->OnLogMessageAdded(event_time, log_source, source_file,
                                source_line, message);
  }

  raw_ptr<OptimizationGuideInternalsPageHandlerImpl> handler_;
  base::RepeatingCallback<bool()> allow_global_logs_callback_;
  base::ScopedObservation<OptimizationGuideLogger,
                          OptimizationGuideLogger::Observer>
      observation_{this};
};

OptimizationGuideInternalsPageHandlerImpl::
    OptimizationGuideInternalsPageHandlerImpl(
        mojo::PendingRemote<optimization_guide_internals::mojom::Page> page,
        OptimizationGuideLogger* profile_logger,
        OptimizationGuideLogger* global_logger,
        base::RepeatingCallback<bool()> allow_global_logs_callback)
    : page_(std::move(page)) {
  CHECK(!global_logger || global_logger != profile_logger);
  if (profile_logger) {
    profile_logger_observation_.Observe(profile_logger);
  }
  if (global_logger && allow_global_logs_callback &&
      allow_global_logs_callback.Run()) {
    global_logger_observer_ = std::make_unique<GlobalLoggerObserver>(
        this, global_logger, std::move(allow_global_logs_callback));
  }
}

OptimizationGuideInternalsPageHandlerImpl::
    ~OptimizationGuideInternalsPageHandlerImpl() = default;

void OptimizationGuideInternalsPageHandlerImpl::OnLogMessageAdded(
    base::Time event_time,
    optimization_guide_common::mojom::LogSource log_source,
    const std::string& source_file,
    int source_line,
    const std::string& message) {
  page_->OnLogMessageAdded(event_time, log_source, source_file, source_line,
                           message);
}

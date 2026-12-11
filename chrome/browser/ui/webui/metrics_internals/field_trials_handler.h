// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_METRICS_INTERNALS_FIELD_TRIALS_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_METRICS_INTERNALS_FIELD_TRIALS_HANDLER_H_

#include <memory>

#include "components/metrics/debug/field_trials_handler_base.h"
#include "content/public/browser/web_ui_message_handler.h"

// LINT.IfChange(field_trials_handler)

// UI Handler for the Field Trials tab of chrome://metrics-internals.
class FieldTrialsHandler : public content::WebUIMessageHandler,
                           public metrics::FieldTrialsHandlerBase::Delegate {
 public:
  // `show_names` controls whether unhashed study and group names are returned
  // to the page. `can_modify` controls whether the handler allows mutating
  // Local State overrides or restarting the browser.
  FieldTrialsHandler(bool show_names, bool can_modify);
  ~FieldTrialsHandler() override;

  // content::WebUIMessageHandler:
  void RegisterMessages() override;

  // metrics::FieldTrialsHandlerBase::Delegate:
  void ResolvePageCallback(const base::ValueView callback_id,
                           const base::ValueView response) override;

 private:
  void HandleFetchState(const base::ListValue& args);
  void HandleSetEnrollState(const base::ListValue& args);
  void HandleRestart(const base::ListValue& args);
  void HandleLookupTrialOrGroupName(const base::ListValue& args);

  const bool can_modify_;
  std::unique_ptr<metrics::FieldTrialsHandlerBase> base_handler_;
};

// LINT.ThenChange(//ios/chrome/browser/webui/ui_bundled/metrics_internals/field_trials_handler.h)

#endif  // CHROME_BROWSER_UI_WEBUI_METRICS_INTERNALS_FIELD_TRIALS_HANDLER_H_

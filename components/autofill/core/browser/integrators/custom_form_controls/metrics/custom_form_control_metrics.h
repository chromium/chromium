// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_CUSTOM_FORM_CONTROLS_METRICS_CUSTOM_FORM_CONTROL_METRICS_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_CUSTOM_FORM_CONTROLS_METRICS_CUSTOM_FORM_CONTROL_METRICS_H_

#include "base/functional/callback_forward.h"
#include "base/time/time.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-forward.h"

namespace autofill::autofill_metrics {

// The calls of `mojom::CustomFormControlAgent` whose results are logged.
enum class CustomFormControlOperation {
  kLoadScript,
  kSetValue,
  kClosePopover,
};

// Logs the time it took to fill the custom form controls of a form, from when
// the fill of the form started until the last custom form control was handled.
void LogCustomFormControlFillLatency(base::TimeDelta latency);

// Returns a callback that logs the result of loading the custom form control
// script and, if it was loaded successfully, the time since this call.
base::OnceCallback<void(mojom::CustomFormControlOperationResult)>
CreateCustomFormControlScriptLoadLoggingCallback();

// Logs the `result` of a call of `operation`.
void LogCustomFormControlOperationResult(
    CustomFormControlOperation operation,
    mojom::CustomFormControlOperationResult result);

}  // namespace autofill::autofill_metrics

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_CUSTOM_FORM_CONTROLS_METRICS_CUSTOM_FORM_CONTROL_METRICS_H_

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/custom_form_controls/metrics/custom_form_control_metrics.h"

#include <string_view>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"

namespace autofill::autofill_metrics {

namespace {

std::string_view GetOperationName(CustomFormControlOperation operation) {
  switch (operation) {
    case CustomFormControlOperation::kLoadScript:
      return "LoadScript";
    case CustomFormControlOperation::kSetValue:
      return "SetValue";
    case CustomFormControlOperation::kClosePopover:
      return "ClosePopover";
  }
  NOTREACHED();
}

}  // namespace

void LogCustomFormControlFillLatency(base::TimeDelta latency) {
  base::UmaHistogramTimes("Autofill.CustomFormControls.FillLatency", latency);
}

base::OnceCallback<void(mojom::CustomFormControlOperationResult)>
CreateCustomFormControlScriptLoadLoggingCallback() {
  return base::BindOnce(
      [](base::TimeTicks load_start_time,
         mojom::CustomFormControlOperationResult result) {
        LogCustomFormControlOperationResult(
            CustomFormControlOperation::kLoadScript, result);
        if (result == mojom::CustomFormControlOperationResult::kSuccess) {
          base::UmaHistogramTimes(
              "Autofill.CustomFormControls.ScriptLoadLatency",
              base::TimeTicks::Now() - load_start_time);
        }
      },
      base::TimeTicks::Now());
}

void LogCustomFormControlOperationResult(
    CustomFormControlOperation operation,
    mojom::CustomFormControlOperationResult result) {
  base::UmaHistogramEnumeration(
      base::StrCat({"Autofill.CustomFormControls.OperationResult.",
                    GetOperationName(operation)}),
      result);
}

}  // namespace autofill::autofill_metrics

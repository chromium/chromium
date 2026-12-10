// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/public/cpp/bindings/lib/validation_errors.h"

#include <string>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/dcheck_is_on.h"
#include "base/debug/crash_logging.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "build/build_config.h"
#include "mojo/public/cpp/bindings/lib/validation_context.h"
#include "mojo/public/cpp/bindings/message.h"

namespace mojo {
namespace internal {
namespace {

std::string ArrayExpectedSizeErrorToString(
    const ArrayExpectedSizeError& details) {
  return base::StringPrintf("%s: array size - %zu; expected size - %zu",
                            details.message, details.size,
                            details.expected_size);
}

std::string ArrayIndexErrorToString(const ArrayIndexError& details) {
  return base::StringPrintf("%s: array size - %zu; index - %zu",
                            details.message, details.size, details.index);
}

base::RepeatingCallback<void(ValidationError)>* g_validation_error_callback =
    nullptr;
base::RepeatingCallback<void(ValidationError, SendValidation)>*
    g_serialization_warning_callback = nullptr;
bool g_suppress_logging = false;

std::string MessageHeaderAsHexString(Message* message) {
  if (!message) {
    return "<null>";
  }
  if (message->data_num_bytes() < sizeof(*message->header())) {
    return base::StrCat(
        {"<incomplete>", base::HexEncode(message->data_as_span())});
  }
  return base::HexEncode(base::byte_span_from_ref(*message->header()));
}

bool ReportSerializationWarning(ValidationError error,
                                SendValidation validation_type) {
  if (g_serialization_warning_callback) {
    (*g_serialization_warning_callback).Run(error, validation_type);
    return true;
  }

  return false;
}

}  // namespace

const char* ValidationErrorToString(ValidationError error) {
  switch (error) {
    case VALIDATION_ERROR_NONE:
      return "VALIDATION_ERROR_NONE";
    case VALIDATION_ERROR_MISALIGNED_OBJECT:
      return "VALIDATION_ERROR_MISALIGNED_OBJECT";
    case VALIDATION_ERROR_ILLEGAL_MEMORY_RANGE:
      return "VALIDATION_ERROR_ILLEGAL_MEMORY_RANGE";
    case VALIDATION_ERROR_UNEXPECTED_STRUCT_HEADER:
      return "VALIDATION_ERROR_UNEXPECTED_STRUCT_HEADER";
    case VALIDATION_ERROR_UNEXPECTED_ARRAY_HEADER:
      return "VALIDATION_ERROR_UNEXPECTED_ARRAY_HEADER";
    case VALIDATION_ERROR_ILLEGAL_HANDLE:
      return "VALIDATION_ERROR_ILLEGAL_HANDLE";
    case VALIDATION_ERROR_UNEXPECTED_INVALID_HANDLE:
      return "VALIDATION_ERROR_UNEXPECTED_INVALID_HANDLE";
    case VALIDATION_ERROR_ILLEGAL_POINTER:
      return "VALIDATION_ERROR_ILLEGAL_POINTER";
    case VALIDATION_ERROR_UNEXPECTED_NULL_POINTER:
      return "VALIDATION_ERROR_UNEXPECTED_NULL_POINTER";
    case VALIDATION_ERROR_ILLEGAL_INTERFACE_ID:
      return "VALIDATION_ERROR_ILLEGAL_INTERFACE_ID";
    case VALIDATION_ERROR_UNEXPECTED_INVALID_INTERFACE_ID:
      return "VALIDATION_ERROR_UNEXPECTED_INVALID_INTERFACE_ID";
    case VALIDATION_ERROR_MESSAGE_HEADER_INVALID_FLAGS:
      return "VALIDATION_ERROR_MESSAGE_HEADER_INVALID_FLAGS";
    case VALIDATION_ERROR_MESSAGE_HEADER_MISSING_REQUEST_ID:
      return "VALIDATION_ERROR_MESSAGE_HEADER_MISSING_REQUEST_ID";
    case VALIDATION_ERROR_MESSAGE_HEADER_UNKNOWN_METHOD:
      return "VALIDATION_ERROR_MESSAGE_HEADER_UNKNOWN_METHOD";
    case VALIDATION_ERROR_DIFFERENT_SIZED_ARRAYS_IN_MAP:
      return "VALIDATION_ERROR_DIFFERENT_SIZED_ARRAYS_IN_MAP";
    case VALIDATION_ERROR_UNKNOWN_UNION_TAG:
      return "VALIDATION_ERROR_UNKNOWN_UNION_TAG";
    case VALIDATION_ERROR_UNKNOWN_ENUM_VALUE:
      return "VALIDATION_ERROR_UNKNOWN_ENUM_VALUE";
    case VALIDATION_ERROR_DESERIALIZATION_FAILED:
      return "VALIDATION_ERROR_DESERIALIZATION_FAILED";
    case VALIDATION_ERROR_MAX_RECURSION_DEPTH:
      return "VALIDATION_ERROR_MAX_RECURSION_DEPTH";
  }

  return "Unknown error";
}

NOINLINE void ReportValidationError(ValidationContext* context,
                                    ValidationError error,
                                    const char* description) {
  SCOPED_CRASH_KEY_STRING64("mojo-message", "header-bytes",
                            MessageHeaderAsHexString(context->message()));

  if (g_validation_error_callback) {
    (*g_validation_error_callback).Run(error);
    return;
  }

  if (description) {
    if (!g_suppress_logging) {
      LOG(ERROR) << "Invalid message: " << ValidationErrorToString(error)
                 << " (" << description << ")";
    }
    if (context->message()) {
      context->message()->NotifyBadMessage(
          base::StringPrintf("Validation failed for %s [%s (%s)]",
                             context->GetFullDescription().c_str(),
                             ValidationErrorToString(error), description));
    }
  } else {
    if (!g_suppress_logging) {
      LOG(ERROR) << "Invalid message: " << ValidationErrorToString(error);
    }
    if (context->message()) {
      context->message()->NotifyBadMessage(
          base::StringPrintf("Validation failed for %s [%s]",
                             context->GetFullDescription().c_str(),
                             ValidationErrorToString(error)));
    }
  }
}

void ReportValidationError(ValidationContext* context,
                           ValidationError error,
                           const ArrayIndexError& details) {
  ReportValidationError(context, error,
                        ArrayIndexErrorToString(details).c_str());
}

void ReportValidationError(ValidationContext* context,
                           ValidationError error,
                           const ArrayExpectedSizeError& error_info) {
  ReportValidationError(context, error,
                        ArrayExpectedSizeErrorToString(error_info).c_str());
}

NOINLINE void ReportValidationErrorForMessage(mojo::Message* message,
                                              ValidationError error,
                                              const char* interface_name,
                                              unsigned int method_ordinal,
                                              bool is_response) {
  std::string description =
      base::StringPrintf("%s.%d %s", interface_name, method_ordinal,
                         is_response ? " response" : "");
  ValidationContext validation_context(nullptr, 0, 0, 0, message,
                                       description.c_str());
  ReportValidationError(&validation_context, error);
}

NOINLINE void ReportDeserializationErrorForMessage(mojo::Message* message,
                                                   const char* interface_name,
                                                   unsigned int method_ordinal,
                                                   bool is_response) {
  ReportValidationErrorForMessage(message,
                                  VALIDATION_ERROR_DESERIALIZATION_FAILED,
                                  interface_name, method_ordinal, is_response);
}

bool GetIsValidationErrorLoggingSuppressedForTesting() {
  return g_suppress_logging;
}

void SetIsValidationErrorLoggingSuppressedForTesting(bool suppress_logging) {
  g_suppress_logging = suppress_logging;
}

void SetSerializationWarningCallbackForTesting(
    base::RepeatingCallback<void(ValidationError, SendValidation)>* callback) {
  g_serialization_warning_callback = callback;
}

void SetValidationErrorCallbackForTesting(
    base::RepeatingCallback<void(ValidationError)>* callback) {
  g_validation_error_callback = callback;
}

void HandleSerializationError(ValidationError error, const char* description) {
  if (ReportSerializationWarning(error, SendValidation::kFatal)) {
    return;
  }
  CHECK(false) << "The outgoing message will trigger "
               << ValidationErrorToString(error) << " at the receiving side ("
               << description << ").";
}

void HandleSerializationError(ValidationError error,
                              const ArrayIndexError& details) {
  HandleSerializationError(error, ArrayIndexErrorToString(details).c_str());
}

void HandleSerializationError(ValidationError error,
                              const ArrayExpectedSizeError& details) {
  HandleSerializationError(error,
                           ArrayExpectedSizeErrorToString(details).c_str());
}

#if DCHECK_IS_ON()
void HandleSerializationWarning(ValidationError error,
                                const char* description) {
  if (ReportSerializationWarning(error, SendValidation::kWarning)) {
    return;
  }
  DLOG(FATAL) << "The outgoing message will trigger "
              << ValidationErrorToString(error) << " at the receiving side ("
              << description << ").";
}

void HandleSerializationWarning(ValidationError error,
                                const ArrayIndexError& details) {
  HandleSerializationWarning(error, ArrayIndexErrorToString(details).c_str());
}

void HandleSerializationWarning(ValidationError error,
                                const ArrayExpectedSizeError& details) {
  HandleSerializationWarning(error,
                             ArrayExpectedSizeErrorToString(details).c_str());
}
#endif

}  // namespace internal
}  // namespace mojo

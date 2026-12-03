// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_AI_AI_UTILS_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_AI_AI_UTILS_H_

#include <optional>

#include "base/check_op.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "third_party/blink/public/mojom/ai/ai_common.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/ai_language_model.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/ai_proofreader.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/ai_rewriter.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/ai_summarizer.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/ai_writer.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_expected.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_sampling_mode.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_thinking_effort.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_performance_preference.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_proofreader_create_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rewriter_create_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_summarizer_create_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_writer_create_options.h"
#include "third_party/blink/renderer/core/dom/abort_signal.h"
#include "third_party/blink/renderer/modules/ai/availability.h"
#include "third_party/blink/renderer/modules/ai/exception_helpers.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"

namespace blink {

class ExecutionContext;
class LanguageModelCreateCoreOptions;
class LanguageModelMessageContent;
class LocalDOMWindow;
class ScriptState;

static constexpr uint64_t kNormalizedDownloadProgressMax = 0x10000;

// Checks if a base::Value contains any Type::NONE values.
// V8ValueConverter returns Type::NONE for circular references and unsupported
// types embedded within dictionaries/lists.
MODULES_EXPORT bool ContainsNoneType(const base::Value& value);

// Converts IDL sampling mode to Mojo enum.
MODULES_EXPORT mojom::blink::AILanguageModelSamplingMode
ConvertSamplingModeToMojo(V8LanguageModelSamplingMode sampling_mode);

MODULES_EXPORT std::optional<V8LanguageModelSamplingMode>
ConvertSamplingModeToV8(
    std::optional<mojom::blink::AILanguageModelSamplingMode> sampling_mode);

// Converts an IDL thinking effort to the Mojo enum.
MODULES_EXPORT mojom::blink::AILanguageModelThinkingEffort
ConvertThinkingEffortToMojo(V8LanguageModelThinkingEffort effort);

// Converts a Mojo thinking effort to the IDL enum.
MODULES_EXPORT V8LanguageModelThinkingEffort
ConvertThinkingEffortToV8(mojom::blink::AILanguageModelThinkingEffort effort);

// Converts string language codes to AILanguageCode mojo struct.
MODULES_EXPORT Vector<mojom::blink::AILanguageCodePtr> ToMojoLanguageCodes(
    const Vector<String>& language_codes);

// Converts IDL performance preference to Mojo enum.
MODULES_EXPORT mojom::blink::PerformancePreference ToMojoPerformancePreference(
    V8PerformancePreference preference);

enum class SamplingParamsOptionError {
  kOnlyOneOfTopKAndTemperatureIsProvided,
  kInvalidTopK,
  kInvalidTemperature,
};
// Performs check on the sampling params option and return the constructed
// AILanguageModelSamplingParamsPtr if the option is valid, or a DOMException
// otherwise.
MODULES_EXPORT base::expected<mojom::blink::AILanguageModelSamplingParamsPtr,
                              SamplingParamsOptionError>
ResolveSamplingParamsOption(const LanguageModelCreateCoreOptions* options,
                            ExecutionContext* execution_context);

mojom::blink::AISummarizerCreateOptionsPtr ToMojoSummarizerCreateOptions(
    const SummarizerCreateOptions* options);
mojom::blink::AISummarizerCreateOptionsPtr ToMojoSummarizerCreateOptions(
    const SummarizerCreateCoreOptions* core_options);
mojom::blink::AIWriterCreateOptionsPtr ToMojoWriterCreateOptions(
    const WriterCreateOptions* options);
mojom::blink::AIWriterCreateOptionsPtr ToMojoWriterCreateOptions(
    const WriterCreateCoreOptions* core_options);
mojom::blink::AIRewriterCreateOptionsPtr ToMojoRewriterCreateOptions(
    const RewriterCreateOptions* options);
mojom::blink::AIRewriterCreateOptionsPtr ToMojoRewriterCreateOptions(
    const RewriterCreateCoreOptions* core_options);
mojom::blink::AIProofreaderCreateOptionsPtr ToMojoProofreaderCreateOptions(
    const ProofreaderCreateOptions* options);
mojom::blink::AIProofreaderCreateOptionsPtr ToMojoProofreaderCreateOptions(
    const ProofreaderCreateCoreOptions* core_options);

// Convert language model expected inputs or outputs to the matching mojo type.
Vector<mojom::blink::AILanguageModelExpectedPtr> ToMojoExpectations(
    const HeapVector<Member<LanguageModelExpected>>& expected);

// Converts a vector of ToolCall mojo structs to a vector of
// LanguageModelMessageContent with type "tool-call".
// Exceptions are reported via exception_state if tool call creation fails.
HeapVector<Member<LanguageModelMessageContent>> ConvertMojoToolCallsToMessages(
    ScriptState* script_state,
    const Vector<mojom::blink::ToolCallPtr>& tool_calls,
    ExceptionState& exception_state);

// Implementation of LookupMatchingLocaleByBestFit
// (https://tc39.es/ecma402/#sec-lookupmatchinglocalebybestfit) as
// LookupMatchingLocaleByPrefix
// (https://tc39.es/ecma402/#sec-lookupmatchinglocalebyprefix) assuming
// `available_languages` contains no extension.
template <typename SetType>
std::optional<String> LookupMatchingLocaleByBestFit(
    const SetType& available_languages,
    const String& requested_language) {
  String prefix = requested_language;
  while (prefix != "") {
    if (available_languages.contains(prefix.Ascii())) {
      return prefix;
    }
    int pos = prefix.rfind('-');
    if (pos == -1) {
      pos = 0;
    }
    prefix = prefix.substr(0, pos);
  }
  return std::nullopt;
}

// Returns a set of language codes that best fit the `requested_languages` given
// `available_languages`
template <typename SetType>
std::optional<Vector<String>> GetBestFitLanguages(
    const SetType& available_languages,
    const Vector<String>& requested_languages) {
  Vector<String> languages;
  for (const String& language : requested_languages) {
    std::optional<String> best_match =
        LookupMatchingLocaleByBestFit(available_languages, language);

    if (!best_match) {
      return std::nullopt;
    }

    // Insert if there's no duplicate.
    if (!languages.Contains(*best_match)) {
      languages.push_back(*std::move(best_match));
    }
  }
  return languages;
}

// Validates and canonicalizes a list of BCP47 formatted language strings.
// Returns nullopt if any of the languages are invalid, otherwise returns the
// canonicalized languages.
std::optional<Vector<String>> ValidateAndCanonicalizeBCP47Languages(
    v8::Isolate* isolate,
    const Vector<String>& languages);

// Returns whether model availability status requires user activation for
// creating a client.
bool RequiresUserActivation(Availability availability);

// Validates that user activation requirements are met for creating a session.
MODULES_EXPORT bool MeetsUserActivationRequirements(LocalDOMWindow* window);

// Returns true if an ad script is currently on the V8 stack.
MODULES_EXPORT bool IsAdScriptInStack(ExecutionContext* execution_context);

// Reports out-of-process AI execution duration to the frame's page load
// metrics if positive.
MODULES_EXPORT void ReportAiCpuTiming(ExecutionContext* execution_context,
                                      bool is_ad_script_in_stack,
                                      base::TimeDelta execution_duration);

// Runs `callback` on destruction unless `Reset` is called.
class RunOnDestruction {
 public:
  explicit RunOnDestruction(base::OnceClosure callback);
  ~RunOnDestruction();

  RunOnDestruction(const RunOnDestruction&) = delete;
  RunOnDestruction& operator=(const RunOnDestruction&) = delete;

  RunOnDestruction(RunOnDestruction&& other) = default;
  RunOnDestruction& operator=(RunOnDestruction&& other) = default;

  void Reset();

 private:
  base::OnceClosure callback_;
};

// Returns a closure that rejects `resolver` if it's destroyed before being run.
template <typename Resolver>
base::OnceClosure RejectOnDestruction(Resolver* resolver) {
  CHECK(resolver);
  RunOnDestruction run_on_destruction(BindOnce(
      [](Resolver* resolver) {
        // Heap termination can clear persistent handles before their owning
        // callbacks are destroyed.
        if (resolver) {
          resolver->Reject();
        }
      },
      WrapPersistent(resolver)));

  return BindOnce(
      [](RunOnDestruction resolver_holder) { resolver_holder.Reset(); },
      std::move(run_on_destruction));
}

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_AI_AI_UTILS_H_

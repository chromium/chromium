// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_RENDERER_ACCESSIBILITY_READ_ANYTHING_READ_ANYTHING_TEXT_ANALYZER_H_
#define CHROME_RENDERER_ACCESSIBILITY_READ_ANYTHING_READ_ANYTHING_TEXT_ANALYZER_H_

#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/threading/sequence_bound.h"

namespace base {
class File;
}  // namespace base

class DependencyParserModel;

// Renderer entry point for model-backed text analysis, owned by
// `ReadAnythingAppController`.
class ReadAnythingTextAnalyzer {
 public:
  // Reply from the browser process with the dependency parser model file.
  using DependencyParserModelCallback = base::OnceCallback<void(base::File)>;

  // Forwards a request for the dependency parser model file to the browser
  // process. Supplied by the controller, which owns the mojo remote.
  using RequestDependencyParserModelCallback =
      base::RepeatingCallback<void(DependencyParserModelCallback)>;

  // Uses the dependency parser model shared by the renderer process, which is
  // created on first use. `request_dependency_parser_model_callback` may be
  // null when phrase highlighting is disabled.
  explicit ReadAnythingTextAnalyzer(
      RequestDependencyParserModelCallback
          request_dependency_parser_model_callback);
  // `dependency_parser_model` must be non-null and outlive this analyzer.
  ReadAnythingTextAnalyzer(
      RequestDependencyParserModelCallback
          request_dependency_parser_model_callback,
      base::SequenceBound<DependencyParserModel>* dependency_parser_model);
  ReadAnythingTextAnalyzer(const ReadAnythingTextAnalyzer&) = delete;
  ReadAnythingTextAnalyzer& operator=(const ReadAnythingTextAnalyzer&) = delete;
  ~ReadAnythingTextAnalyzer();

  // Checks local model availability asynchronously and requests the model file
  // if it's missing.
  void Initialize();

  // Calculates phrase boundaries for each of `sentences` using the
  // dependency parser model. If the model isn't ready, `callback` gets an empty
  // list for each sentence. `callback` isn't run if phrase highlighting is
  // disabled or `sentences` is empty.
  void RequestPhraseBoundaries(
      const std::vector<std::u16string>& sentences,
      base::OnceCallback<void(std::vector<std::vector<int>>)> callback);

 private:
  // Returns `dependency_parser_model_` if set, or else the model shared by the
  // renderer process.
  base::SequenceBound<DependencyParserModel>& GetDependencyParserModel();

  void OnDependencyParserModelAvailabilityChecked(bool is_available);

  // Called when a new dependency parser model file has been loaded and is
  // available.
  void UpdateDependencyParserModel(base::File model_file);

  const RequestDependencyParserModelCallback
      request_dependency_parser_model_callback_;

  // Null when using the dependency parser model shared by the renderer process.
  const raw_ptr<base::SequenceBound<DependencyParserModel>>
      dependency_parser_model_;

  base::WeakPtrFactory<ReadAnythingTextAnalyzer> weak_ptr_factory_{this};
};

#endif  // CHROME_RENDERER_ACCESSIBILITY_READ_ANYTHING_READ_ANYTHING_TEXT_ANALYZER_H_

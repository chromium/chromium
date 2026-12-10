// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/accessibility/read_anything/read_anything_text_analyzer.h"

#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/files/file.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/no_destructor.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/threading/sequence_bound.h"
#include "chrome/renderer/accessibility/phrase_segmentation/dependency_parser_model.h"
#include "ui/accessibility/accessibility_features.h"

namespace {

// Returns the dependency parser model for this renderer process.
// All access to this model is asynchronous and safely executed on a background
// sequenced task runner.
base::SequenceBound<DependencyParserModel>& GetSharedDependencyParserModel() {
  static base::NoDestructor<base::SequenceBound<DependencyParserModel>>
      instance;
  if (instance->is_null()) {
    *instance = base::SequenceBound<DependencyParserModel>(
        base::ThreadPool::CreateSequencedTaskRunner(
            {base::MayBlock(), base::TaskPriority::BEST_EFFORT}));
  }
  return *instance;
}

}  // namespace

ReadAnythingTextAnalyzer::ReadAnythingTextAnalyzer(
    RequestDependencyParserModelCallback
        request_dependency_parser_model_callback)
    : request_dependency_parser_model_callback_(
          std::move(request_dependency_parser_model_callback)) {}

ReadAnythingTextAnalyzer::ReadAnythingTextAnalyzer(
    RequestDependencyParserModelCallback
        request_dependency_parser_model_callback,
    base::SequenceBound<DependencyParserModel>* dependency_parser_model)
    : request_dependency_parser_model_callback_(
          std::move(request_dependency_parser_model_callback)),
      dependency_parser_model_(dependency_parser_model) {
  CHECK(dependency_parser_model_);
}

ReadAnythingTextAnalyzer::~ReadAnythingTextAnalyzer() = default;

void ReadAnythingTextAnalyzer::Initialize() {
  if (!features::IsReadAnythingReadAloudPhraseHighlightingEnabled()) {
    return;
  }

  GetDependencyParserModel()
      .AsyncCall(&DependencyParserModel::IsAvailable)
      .Then(base::BindOnce(
          &ReadAnythingTextAnalyzer::OnDependencyParserModelAvailabilityChecked,
          weak_ptr_factory_.GetWeakPtr()));
}

void ReadAnythingTextAnalyzer::RequestPhraseBoundaries(
    const std::vector<std::u16string>& sentences,
    base::OnceCallback<void(std::vector<std::vector<int>>)> callback) {
  if (!features::IsReadAnythingReadAloudPhraseHighlightingEnabled() ||
      sentences.empty()) {
    return;
  }

  // If the model isn't available yet, this returns an empty list of
  // boundaries for each sentence.
  GetDependencyParserModel()
      .AsyncCall(&DependencyParserModel::GetPhraseBoundariesForSentences)
      .WithArgs(sentences)
      .Then(std::move(callback));
}

base::SequenceBound<DependencyParserModel>&
ReadAnythingTextAnalyzer::GetDependencyParserModel() {
  return dependency_parser_model_ ? *dependency_parser_model_
                                  : GetSharedDependencyParserModel();
}

void ReadAnythingTextAnalyzer::OnDependencyParserModelAvailabilityChecked(
    bool is_available) {
  if (is_available) {
    return;
  }

  CHECK(request_dependency_parser_model_callback_);
  request_dependency_parser_model_callback_.Run(
      base::BindOnce(&ReadAnythingTextAnalyzer::UpdateDependencyParserModel,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ReadAnythingTextAnalyzer::UpdateDependencyParserModel(
    base::File model_file) {
  if (!features::IsReadAnythingReadAloudPhraseHighlightingEnabled()) {
    return;
  }

  GetDependencyParserModel()
      .AsyncCall(&DependencyParserModel::UpdateWithFile)
      .WithArgs(std::move(model_file));
}

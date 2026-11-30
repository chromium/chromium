// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dictation/callback_target.h"

#include <utility>

#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "components/tabs/public/tab_interface.h"

namespace dictation {

CallbackTarget::CallbackTarget(tabs::TabInterface* host_tab,
                               std::optional<DictationUrlCategory> url_category,
                               CommitCallback on_commit,
                               CompositionCallback on_composition)
    : host_tab_(host_tab ? host_tab->GetWeakPtr() : nullptr),
      url_category_(url_category),
      on_commit_(std::move(on_commit)),
      on_composition_(std::move(on_composition)) {}

CallbackTarget::~CallbackTarget() = default;

void CallbackTarget::SetComposition(const std::u16string& text, bool is_final) {
  if (on_composition_) {
    on_composition_.Run(text, is_final);
  }
}

void CallbackTarget::CommitComposition(const std::u16string& text,
                                       base::OnceClosure on_commit_complete) {
  CommitCallback on_commit = std::move(on_commit_);
  if (on_commit_complete) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(on_commit_complete));
  }
  if (on_commit) {
    std::move(on_commit).Run(text);
  }
}

tabs::TabInterface* CallbackTarget::GetHostTab() const {
  return host_tab_.get();
}

std::optional<DictationUrlCategory> CallbackTarget::GetUrlCategory() const {
  return url_category_;
}

}  // namespace dictation

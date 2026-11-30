// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DICTATION_CALLBACK_TARGET_H_
#define CHROME_BROWSER_DICTATION_CALLBACK_TARGET_H_

#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/dictation/metrics.h"
#include "chrome/browser/dictation/target.h"

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace dictation {

// A non-DOM dictation target that delivers transcriptions via callbacks rather
// than directly mutating a DOM element via IME composition.
//
// Used by surfaces (including WebUIs such as the Glic selection overlay) that
// buffer or route transcriptions themselves instead of inline-composing into a
// focused DOM input — for example when live streamed text must stay hidden
// while listening, when Enter/Submit submits the transcript directly without
// first inserting it into the input box, when clicking the mic moves focus off
// the input, or when raw unformatted text (without `FormatTranscription()`) is
// needed.
class CallbackTarget : public Target {
 public:
  using CommitCallback = base::OnceCallback<void(std::u16string)>;
  using CompositionCallback =
      base::RepeatingCallback<void(const std::u16string& text, bool is_final)>;

  CallbackTarget(tabs::TabInterface* host_tab,
                 std::optional<DictationUrlCategory> url_category,
                 CommitCallback on_commit,
                 CompositionCallback on_composition);
  CallbackTarget(const CallbackTarget&) = delete;
  CallbackTarget& operator=(const CallbackTarget&) = delete;
  ~CallbackTarget() override;

  // Target:
  void SetComposition(const std::u16string& text, bool is_final) override;
  void CommitComposition(const std::u16string& text,
                         base::OnceClosure on_commit_complete) override;
  tabs::TabInterface* GetHostTab() const override;
  std::optional<DictationUrlCategory> GetUrlCategory() const override;

 private:
  base::WeakPtr<tabs::TabInterface> host_tab_;
  std::optional<DictationUrlCategory> url_category_;
  CommitCallback on_commit_;
  CompositionCallback on_composition_;
};

}  // namespace dictation

#endif  // CHROME_BROWSER_DICTATION_CALLBACK_TARGET_H_

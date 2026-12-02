// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_BRAILLE_DISPLAY_PRIVATE_STUB_BRAILLE_CONTROLLER_H_
#define CHROME_BROWSER_EXTENSIONS_API_BRAILLE_DISPLAY_PRIVATE_STUB_BRAILLE_CONTROLLER_H_

#include "base/memory/raw_ptr.h"
#include "base/memory/singleton.h"
#include "base/observer_list.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "chrome/browser/extensions/api/braille_display_private/braille_controller.h"

namespace extensions {
namespace api {
namespace braille_display_private {

// Stub implementation for the BrailleController interface. Under --test-type,
// GetInstance() returns this singleton and forwards GetDisplayState/WriteDots
// to any active test delegate registered via
// BrailleController::SetInstanceForTesting().
class StubBrailleController : public BrailleController {
 public:
  StubBrailleController();
  ~StubBrailleController() override;

  std::unique_ptr<DisplayState> GetDisplayState() override;
  void WriteDots(const std::vector<uint8_t>& cells,
                 unsigned int cols,
                 unsigned int rows) override;
  void AddObserver(BrailleObserver* observer) override;
  void RemoveObserver(BrailleObserver* observer) override;

  static StubBrailleController* GetInstance();

 private:
  friend class BrailleController;
  friend struct base::DefaultSingletonTraits<StubBrailleController>;

  void SetDelegate(BrailleController* delegate);
  void NotifyDisplayStateChanged(const DisplayState& display_state);
  void NotifyKeyEvent(const KeyEvent& event);

  base::Lock delegate_lock_;
  raw_ptr<BrailleController> delegate_ GUARDED_BY(delegate_lock_) = nullptr;
  base::ObserverList<BrailleObserver>::Unchecked observers_;
};

}  // namespace braille_display_private
}  // namespace api
}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_BRAILLE_DISPLAY_PRIVATE_STUB_BRAILLE_CONTROLLER_H_

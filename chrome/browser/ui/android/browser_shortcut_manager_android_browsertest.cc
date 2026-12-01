// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <android/input.h>
#include <android/keycodes.h>

#include "base/android/jni_android.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/test/base/android/android_browser_test.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/input/native_web_keyboard_event.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/browser_test.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/android/accelerator_manager_android.h"
#include "ui/android/ui_android_features.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/accelerator_manager.h"
#include "ui/events/android/key_event_android.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"

namespace {

using content::KeyboardEventProcessingResult;

class ScopedTestAcceleratorTarget : public ui::AcceleratorTarget {
 public:
  ScopedTestAcceleratorTarget(ui::AcceleratorManagerAndroid* manager,
                              ui::Accelerator accelerator,
                              bool accept)
      : manager_(manager), accelerator_(accelerator), accept_(accept) {
    manager_->RegisterAccelerator(accelerator_,
                                  ui::AcceleratorManager::kHighPriority, this);
  }
  ~ScopedTestAcceleratorTarget() override {
    manager_->UnregisterAccelerator(accelerator_, this);
  }

  bool AcceleratorPressed(const ui::Accelerator& accelerator) override {
    ++press_count_;
    return accept_;
  }
  bool CanHandleAccelerators() const override { return true; }
  int press_count() const { return press_count_; }

 private:
  const raw_ptr<ui::AcceleratorManagerAndroid> manager_;
  const ui::Accelerator accelerator_;
  const bool accept_;
  int press_count_ = 0;
};

KeyboardEventProcessingResult PreHandleCtrlKey(
    content::WebContents* web_contents,
    int android_key_code) {
  ui::KeyEventAndroid key_event(AKEY_EVENT_ACTION_DOWN, android_key_code,
                                AMETA_CTRL_ON);
  input::NativeWebKeyboardEvent web_event(
      base::android::AttachCurrentThread(), key_event.GetJavaObject(),
      blink::WebInputEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kControlKey, base::TimeTicks::Now(),
      android_key_code, /*scancode=*/0, /*unicode_character=*/0,
      /*is_system_key=*/false);
  return web_contents->GetDelegate()->PreHandleKeyboardEvent(web_contents,
                                                             web_event);
}

class BrowserShortcutManagerAndroidBrowserTest : public AndroidBrowserTest {
 public:
  BrowserShortcutManagerAndroidBrowserTest() {
    feature_list_.InitWithFeatures(
        {ui::kAndroidUnifiedKeyboardShortcuts,
         chrome::android::kUniversalKeyboardHandling},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(BrowserShortcutManagerAndroidBrowserTest,
                       PreHandleKeyEventPriorityFiltering) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ui::AcceleratorManagerAndroid* accelerator_manager =
      ui::AcceleratorManagerAndroid::FromWindow(
          web_contents->GetTopLevelNativeWindow());
  ASSERT_TRUE(accelerator_manager);

  // Declining high-priority target on non-reserved Ctrl+D yields to the page.
  const ui::Accelerator ctrl_d(ui::VKEY_D, ui::EF_CONTROL_DOWN);
  {
    ScopedTestAcceleratorTarget target(accelerator_manager, ctrl_d,
                                       /*accept=*/false);
    EXPECT_EQ(KeyboardEventProcessingResult::NOT_HANDLED_IS_SHORTCUT,
              PreHandleCtrlKey(web_contents, AKEYCODE_D));
    EXPECT_EQ(1, target.press_count());
  }

  // Accepting high-priority target on non-reserved Ctrl+D handles pre-renderer.
  {
    ScopedTestAcceleratorTarget target(accelerator_manager, ctrl_d,
                                       /*accept=*/true);
    EXPECT_EQ(KeyboardEventProcessingResult::HANDLED,
              PreHandleCtrlKey(web_contents, AKEYCODE_D));
    EXPECT_EQ(1, target.press_count());
  }

  // Declining high-priority target on reserved Ctrl+T falls through once.
  const ui::Accelerator ctrl_t(ui::VKEY_T, ui::EF_CONTROL_DOWN);
  {
    ScopedTestAcceleratorTarget target(accelerator_manager, ctrl_t,
                                       /*accept=*/false);
    EXPECT_EQ(KeyboardEventProcessingResult::HANDLED,
              PreHandleCtrlKey(web_contents, AKEYCODE_T));
    EXPECT_EQ(1, target.press_count());
  }
}

}  // namespace

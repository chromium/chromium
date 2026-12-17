// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/tab_context_decryption_token_extension.h"

#include <string_view>

#include "base/strings/utf_string_conversions.h"
#include "chrome/test/base/chrome_render_view_test.h"
#include "content/public/renderer/render_frame.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_local_frame.h"

namespace {

// Regression tests for crbug.com/597111853: verify that
// `TabContextDecryptionTokenExtension::Install()` does not synchronously
// execute page-defined accessors or Proxy traps on `window.chrome` or
// `Object.prototype` (which could detach the frame and destroy the extension
// while `Install()` is still on the stack), and handles non-configurable or
// exotic properties without crashing.
class TabContextDecryptionTokenExtensionBrowserTest
    : public ChromeRenderViewTest {
 protected:
  void LoadFrameWithChildIframe() {
    LoadHTML("<!doctype html><iframe id='target' name='target'></iframe>");
    ASSERT_NE(GetTargetRenderFrame(), nullptr);
  }

  content::RenderFrame* GetTargetRenderFrame() {
    blink::WebFrame* child_frame =
        GetMainFrame()->FindFrameByName(blink::WebString::FromUtf8("target"));
    if (!child_frame || !child_frame->IsWebLocalFrame()) {
      return nullptr;
    }
    return content::RenderFrame::FromWebFrame(child_frame->ToWebLocalFrame());
  }

  void InstallIntoTargetFrame() {
    content::RenderFrame* target_frame = GetTargetRenderFrame();
    ASSERT_NE(target_frame, nullptr);
    TabContextDecryptionTokenExtension::CreateAndInstallForTesting(
        target_frame);
  }

  int EvalInt(std::string_view script) {
    int result = -1;
    EXPECT_TRUE(
        ExecuteJavaScriptAndReturnIntValue(base::UTF8ToUTF16(script), &result));
    return result;
  }
};

TEST_F(TabContextDecryptionTokenExtensionBrowserTest, DoesNotInvokeOwnGetter) {
  LoadFrameWithChildIframe();
  ExecuteJavaScriptForTests(R"(
    window.callbackCalls = 0;
    const target = document.getElementById('target');
    Object.defineProperty(target.contentWindow, 'chrome', {
      configurable: true,
      get() {
        window.callbackCalls++;
        target.remove();
        return {};
      },
    });
  )");

  InstallIntoTargetFrame();

  EXPECT_EQ(0, EvalInt("window.callbackCalls"));
  EXPECT_EQ(
      1, EvalInt("typeof document.getElementById('target').contentWindow"
                 ".chrome.getContainerDecryptionToken === 'function' ? 1 : 0"));
}

TEST_F(TabContextDecryptionTokenExtensionBrowserTest,
       DoesNotInvokeForeignRealmObjectSetter) {
  LoadFrameWithChildIframe();
  ExecuteJavaScriptForTests(R"(
    window.callbackCalls = 0;
    const target = document.getElementById('target');
    const hook = {};
    Object.defineProperty(hook, 'getContainerDecryptionToken', {
      configurable: true,
      set() {
        window.callbackCalls++;
        target.remove();
      },
    });
    Object.defineProperty(target.contentWindow, 'chrome', {
      configurable: true,
      value: hook,
    });
  )");

  InstallIntoTargetFrame();

  EXPECT_EQ(0, EvalInt("window.callbackCalls"));
  EXPECT_EQ(
      1, EvalInt("typeof document.getElementById('target').contentWindow"
                 ".chrome.getContainerDecryptionToken === 'function' ? 1 : 0"));
}

TEST_F(TabContextDecryptionTokenExtensionBrowserTest,
       DoesNotInvokeSameRealmObjectSetter) {
  LoadFrameWithChildIframe();
  ExecuteJavaScriptForTests(R"(
    window.callbackCalls = 0;
    const target = document.getElementById('target');
    const hook = new target.contentWindow.Object();
    target.contentWindow.Object.defineProperty(
        hook, 'getContainerDecryptionToken', {
          configurable: true,
          set() {
            window.callbackCalls++;
            target.remove();
          },
        });
    Object.defineProperty(target.contentWindow, 'chrome', {
      configurable: true,
      value: hook,
    });
  )");

  InstallIntoTargetFrame();

  EXPECT_EQ(0, EvalInt("window.callbackCalls"));
  EXPECT_EQ(
      1, EvalInt("typeof document.getElementById('target').contentWindow"
                 ".chrome.getContainerDecryptionToken === 'function' ? 1 : 0"));
}

TEST_F(TabContextDecryptionTokenExtensionBrowserTest,
       DoesNotInvokeSameRealmProxyTraps) {
  LoadFrameWithChildIframe();
  ExecuteJavaScriptForTests(R"(
    window.callbackCalls = 0;
    const target = document.getElementById('target');
    const proxy = new target.contentWindow.Proxy({}, {
      defineProperty() {
        window.callbackCalls++;
        target.remove();
        return true;
      },
      set() {
        window.callbackCalls++;
        target.remove();
        return true;
      },
    });
    Object.defineProperty(target.contentWindow, 'chrome', {
      configurable: true,
      value: proxy,
    });
  )");

  InstallIntoTargetFrame();

  EXPECT_EQ(0, EvalInt("window.callbackCalls"));
  EXPECT_EQ(
      1, EvalInt("typeof document.getElementById('target').contentWindow"
                 ".chrome.getContainerDecryptionToken === 'function' ? 1 : 0"));
}

TEST_F(TabContextDecryptionTokenExtensionBrowserTest,
       DoesNotInvokeObjectPrototypeAccessors) {
  LoadFrameWithChildIframe();
  ExecuteJavaScriptForTests(R"(
    window.callbackCalls = 0;
    const target = document.getElementById('target');
    delete target.contentWindow.chrome;
    target.contentWindow.Object.defineProperty(
        target.contentWindow.Object.prototype, 'chrome', {
          configurable: true,
          get() {
            window.callbackCalls++;
            target.remove();
            return {};
          },
          set() {
            window.callbackCalls++;
            target.remove();
          },
        });
    target.contentWindow.Object.defineProperty(
        target.contentWindow.Object.prototype, 'getContainerDecryptionToken', {
          configurable: true,
          get() {
            window.callbackCalls++;
            target.remove();
            return undefined;
          },
          set() {
            window.callbackCalls++;
            target.remove();
          },
        });
  )");
  ASSERT_EQ(
      1,
      EvalInt("Object.getOwnPropertyDescriptor("
              "document.getElementById('target').contentWindow, 'chrome') === "
              "undefined ? 1 : 0"));

  InstallIntoTargetFrame();

  EXPECT_EQ(0, EvalInt("window.callbackCalls"));
  EXPECT_EQ(
      1, EvalInt("typeof document.getElementById('target').contentWindow"
                 ".chrome.getContainerDecryptionToken === 'function' ? 1 : 0"));
}

TEST_F(TabContextDecryptionTokenExtensionBrowserTest,
       ToleratesNonConfigurableNonObjectProperty) {
  LoadFrameWithChildIframe();
  ExecuteJavaScriptForTests(R"(
    const target = document.getElementById('target');
    Object.defineProperty(target.contentWindow, 'chrome', {
      configurable: false,
      writable: false,
      value: null,
    });
  )");

  InstallIntoTargetFrame();

  EXPECT_EQ(1, EvalInt("document.getElementById('target').contentWindow"
                       ".chrome === null ? 1 : 0"));
}

TEST_F(TabContextDecryptionTokenExtensionBrowserTest,
       ToleratesNonConfigurableMethodAccessor) {
  LoadFrameWithChildIframe();
  ExecuteJavaScriptForTests(R"(
    window.callbackCalls = 0;
    const target = document.getElementById('target');
    const hook = new target.contentWindow.Object();
    target.contentWindow.Object.defineProperty(
        hook, 'getContainerDecryptionToken', {
          configurable: false,
          set() {
            window.callbackCalls++;
            target.remove();
          },
        });
    Object.defineProperty(target.contentWindow, 'chrome', {
      configurable: true,
      value: hook,
    });
  )");

  InstallIntoTargetFrame();

  EXPECT_EQ(0, EvalInt("window.callbackCalls"));
  EXPECT_EQ(
      1, EvalInt("document.getElementById('target').contentWindow"
                 ".chrome.getContainerDecryptionToken === undefined ? 1 : 0"));
}

TEST_F(TabContextDecryptionTokenExtensionBrowserTest,
       DoesNotInstallOnGlobalObject) {
  LoadFrameWithChildIframe();
  ExecuteJavaScriptForTests(R"(
    const target = document.getElementById('target');
    Object.defineProperty(target.contentWindow, 'chrome', {
      configurable: true,
      value: target.contentWindow,
    });
  )");

  InstallIntoTargetFrame();

  EXPECT_EQ(1, EvalInt("document.getElementById('target').contentWindow"
                       ".getContainerDecryptionToken === undefined ? 1 : 0"));
}

}  // namespace

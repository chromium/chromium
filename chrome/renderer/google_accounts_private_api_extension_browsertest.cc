// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/google_accounts_private_api_extension.h"

#include <string_view>

#include "base/strings/utf_string_conversions.h"
#include "chrome/test/base/chrome_render_view_test.h"
#include "content/public/renderer/render_frame.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_local_frame.h"

// Verifies that `GoogleAccountsPrivateApiExtension::InjectScript()` does not
// synchronously execute page-defined accessors or Proxy traps on
// `window.OAuthConsent` (which could detach the frame and destroy the
// extension while `InjectScript()` is on the stack) and handles
// non-configurable properties without crashing.
class GoogleAccountsPrivateApiExtensionTest : public ChromeRenderViewTest {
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

  void InjectIntoTargetFrame() {
    content::RenderFrame* target_frame = GetTargetRenderFrame();
    ASSERT_NE(target_frame, nullptr);
    auto* extension = new GoogleAccountsPrivateApiExtension(target_frame);
    extension->InjectScript();
  }

  int EvalInt(std::string_view script) {
    int result = -1;
    EXPECT_TRUE(
        ExecuteJavaScriptAndReturnIntValue(base::UTF8ToUTF16(script), &result));
    return result;
  }
};

TEST_F(GoogleAccountsPrivateApiExtensionTest, DoesNotInvokeOwnGetter) {
  LoadFrameWithChildIframe();
  ExecuteJavaScriptForTests(R"(
    window.callbackCalls = 0;
    const target = document.getElementById('target');
    Object.defineProperty(target.contentWindow, 'OAuthConsent', {
      configurable: true,
      get() {
        window.callbackCalls++;
        target.remove();
        return {};
      },
    });
  )");

  InjectIntoTargetFrame();

  EXPECT_EQ(0, EvalInt("window.callbackCalls"));
  EXPECT_EQ(1,
            EvalInt("typeof document.getElementById('target').contentWindow"
                    ".OAuthConsent.setConsentResult === 'function' ? 1 : 0"));
}

TEST_F(GoogleAccountsPrivateApiExtensionTest,
       DoesNotInvokeForeignRealmObjectSetter) {
  LoadFrameWithChildIframe();
  ExecuteJavaScriptForTests(R"(
    window.callbackCalls = 0;
    const target = document.getElementById('target');
    const hook = {};
    Object.defineProperty(hook, 'setConsentResult', {
      configurable: true,
      set() {
        window.callbackCalls++;
        target.remove();
      },
    });
    Object.defineProperty(target.contentWindow, 'OAuthConsent', {
      configurable: true,
      value: hook,
    });
  )");

  InjectIntoTargetFrame();

  EXPECT_EQ(0, EvalInt("window.callbackCalls"));
  EXPECT_EQ(1,
            EvalInt("typeof document.getElementById('target').contentWindow"
                    ".OAuthConsent.setConsentResult === 'function' ? 1 : 0"));
}

TEST_F(GoogleAccountsPrivateApiExtensionTest,
       DoesNotInvokeSameRealmObjectSetter) {
  LoadFrameWithChildIframe();
  ExecuteJavaScriptForTests(R"(
    window.callbackCalls = 0;
    const target = document.getElementById('target');
    const hook = new target.contentWindow.Object();
    target.contentWindow.Object.defineProperty(hook, 'setConsentResult', {
      configurable: true,
      set() {
        window.callbackCalls++;
        target.remove();
      },
    });
    Object.defineProperty(target.contentWindow, 'OAuthConsent', {
      configurable: true,
      value: hook,
    });
  )");

  InjectIntoTargetFrame();

  EXPECT_EQ(0, EvalInt("window.callbackCalls"));
  EXPECT_EQ(1,
            EvalInt("typeof document.getElementById('target').contentWindow"
                    ".OAuthConsent.setConsentResult === 'function' ? 1 : 0"));
}

TEST_F(GoogleAccountsPrivateApiExtensionTest,
       DoesNotInvokeSameRealmProxyDefinePropertyTrap) {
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
    });
    Object.defineProperty(target.contentWindow, 'OAuthConsent', {
      configurable: true,
      value: proxy,
    });
  )");

  InjectIntoTargetFrame();

  EXPECT_EQ(0, EvalInt("window.callbackCalls"));
  EXPECT_EQ(1,
            EvalInt("typeof document.getElementById('target').contentWindow"
                    ".OAuthConsent.setConsentResult === 'function' ? 1 : 0"));
}

TEST_F(GoogleAccountsPrivateApiExtensionTest,
       DoesNotInvokeObjectPrototypeAccessor) {
  LoadFrameWithChildIframe();
  ExecuteJavaScriptForTests(R"(
    window.callbackCalls = 0;
    const target = document.getElementById('target');
    target.contentWindow.Object.defineProperty(
        target.contentWindow.Object.prototype, 'OAuthConsent', {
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
  )");

  InjectIntoTargetFrame();

  EXPECT_EQ(0, EvalInt("window.callbackCalls"));
  EXPECT_EQ(1,
            EvalInt("typeof document.getElementById('target').contentWindow"
                    ".OAuthConsent.setConsentResult === 'function' ? 1 : 0"));
}

TEST_F(GoogleAccountsPrivateApiExtensionTest,
       ToleratesNonConfigurableNonObjectProperty) {
  LoadFrameWithChildIframe();
  ExecuteJavaScriptForTests(R"(
    const target = document.getElementById('target');
    Object.defineProperty(target.contentWindow, 'OAuthConsent', {
      configurable: false,
      writable: false,
      value: null,
    });
  )");

  InjectIntoTargetFrame();

  EXPECT_EQ(1, EvalInt("document.getElementById('target').contentWindow"
                       ".OAuthConsent === null ? 1 : 0"));
}

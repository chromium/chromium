// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/storage/dom_window_storage.h"

#include <atomic>
#include <cstdint>
#include <string>

#include "base/functional/callback_helpers.h"
#include "base/strings/string_number_conversions.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/web_isolated_world_info.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/modules/storage/storage_namespace.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-primitive.h"

namespace blink {
namespace {

constexpr int32_t kWorldWithStorageAccessId = 21;
constexpr int32_t kWorldWithoutStorageAccessId = 22;

constexpr char kProbeStorageGettersScript[] =
    "(() => {"
    "  let localErr = 'none', sessionErr = 'none';"
    "  try { void window.localStorage; } catch (e) { localErr = e.name; }"
    "  try { void window.sessionStorage; } catch (e) { sessionErr = e.name; }"
    "  return localErr + ',' + sessionErr;"
    "})()";

std::string NextSessionNamespaceId() {
  static std::atomic<int> counter{0};
  return "test-session-storage-namespace-" + base::NumberToString(++counter);
}

class ScopedResetIsolatedWorldInfo {
 public:
  explicit ScopedResetIsolatedWorldInfo(int32_t world_id)
      : world_id_(world_id) {}
  ~ScopedResetIsolatedWorldInfo() {
    SetIsolatedWorldInfo(world_id_, WebIsolatedWorldInfo());
    ClearIsolatedWorldRestrictionForTesting(world_id_);
  }

 private:
  int32_t world_id_;
};

class DOMWindowStorageWorldTest : public SimTest {
 protected:
  void SetUp() override {
    SimTest::SetUp();
    SimRequest request("https://example.com/test.html", "text/html");
    LoadURL("https://example.com/test.html");
    request.Complete("<!doctype html><body>ok</body>");
    GetDocument().GetFrame()->GetSettings()->SetScriptEnabled(true);
    GetDocument().GetFrame()->GetSettings()->SetLocalStorageEnabled(true);
    StorageNamespace::ProvideSessionStorageNamespaceTo(
        *GetDocument().GetPage(), NextSessionNamespaceId());
  }
};

TEST_F(DOMWindowStorageWorldTest, RestrictedWorldCannotGetStorage) {
  ScopedResetIsolatedWorldInfo reset_allowed(kWorldWithStorageAccessId);
  ScopedResetIsolatedWorldInfo reset_blocked(kWorldWithoutStorageAccessId);

  WebIsolatedWorldInfo blocked_info;
  blocked_info.is_restricted = true;
  SetIsolatedWorldInfo(kWorldWithoutStorageAccessId, blocked_info);

  auto* web_frame = static_cast<WebLocalFrame*>(&MainFrame());
  v8::Isolate* isolate =
      ToScriptStateForMainWorld(GetDocument().GetFrame())->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  // Clean up process-global localStorage / sessionStorage state even if an
  // assertion returns early.
  base::ScopedClosureRunner clear_storage(BindOnce(
      [](WebLocalFrame* frame) {
        frame->ExecuteScript(WebScriptSource(WebString::FromUtf8(
            "window.localStorage.clear(); window.sessionStorage.clear();")));
      },
      Unretained(web_frame)));

  // Blocked world accessing the window getters FIRST throws SecurityError
  // without breaking subsequent main-world or allowed-world access.
  v8::Local<v8::Value> blocked_before =
      web_frame->ExecuteScriptInIsolatedWorldAndReturnValue(
          kWorldWithoutStorageAccessId,
          WebScriptSource(WebString::FromUtf8(kProbeStorageGettersScript)),
          BackForwardCacheAware::kAllow);
  ASSERT_TRUE(blocked_before->IsString());
  EXPECT_EQ(ToCoreString(isolate, blocked_before.As<v8::String>()),
            "SecurityError,SecurityError");

  // Main world and default isolated world both retain full read/write access.
  v8::Local<v8::Value> main_js =
      web_frame->ExecuteScriptAndReturnValue(WebScriptSource(
          WebString::FromUtf8("window.localStorage.setItem('k', 'v');"
                              "window.sessionStorage.setItem('sk', 'sv');"
                              "window.localStorage.getItem('k') + ',' + "
                              "window.sessionStorage.getItem('sk')")));
  ASSERT_TRUE(main_js->IsString());
  EXPECT_EQ(ToCoreString(isolate, main_js.As<v8::String>()), "v,sv");

  v8::Local<v8::Value> allowed_js =
      web_frame->ExecuteScriptInIsolatedWorldAndReturnValue(
          kWorldWithStorageAccessId,
          WebScriptSource(
              WebString::FromUtf8("window.localStorage.setItem('k2', 'v2');"
                                  "window.sessionStorage.setItem('sk2', 'sv2');"
                                  "window.localStorage.getItem('k') + ',' + "
                                  "window.sessionStorage.getItem('sk') + ',' + "
                                  "window.localStorage.getItem('k2') + ',' + "
                                  "window.sessionStorage.getItem('sk2')")),
          BackForwardCacheAware::kAllow);
  ASSERT_TRUE(allowed_js->IsString());
  EXPECT_EQ(ToCoreString(isolate, allowed_js.As<v8::String>()), "v,sv,v2,sv2");

  // Even after main world has created and cached both StorageArea objects,
  // the restricted isolated world still throws SecurityError.
  v8::Local<v8::Value> blocked_after =
      web_frame->ExecuteScriptInIsolatedWorldAndReturnValue(
          kWorldWithoutStorageAccessId,
          WebScriptSource(WebString::FromUtf8(kProbeStorageGettersScript)),
          BackForwardCacheAware::kAllow);
  ASSERT_TRUE(blocked_after->IsString());
  EXPECT_EQ(ToCoreString(isolate, blocked_after.As<v8::String>()),
            "SecurityError,SecurityError");
}

TEST_F(DOMWindowStorageWorldTest, StorageEventNotDispatchedInRestrictedWorld) {
  ScopedResetIsolatedWorldInfo reset_allowed(kWorldWithStorageAccessId);
  ScopedResetIsolatedWorldInfo reset_blocked(kWorldWithoutStorageAccessId);

  WebIsolatedWorldInfo blocked_info;
  blocked_info.is_restricted = true;
  SetIsolatedWorldInfo(kWorldWithoutStorageAccessId, blocked_info);

  auto* web_frame = static_cast<WebLocalFrame*>(&MainFrame());
  v8::Isolate* isolate =
      ToScriptStateForMainWorld(GetDocument().GetFrame())->GetIsolate();
  v8::HandleScope handle_scope(isolate);

  web_frame->ExecuteScript(WebScriptSource(WebString::FromUtf8(
      "window._mainEvents = [];"
      "window.addEventListener('storage', e => {"
      "  window._mainEvents.push(e.key + ':' + "
      "      (e.storageArea === window.localStorage ? 'local' : "
      "       e.storageArea === null ? 'null' : 'other'));"
      "});")));
  web_frame->ExecuteScriptInIsolatedWorld(
      kWorldWithStorageAccessId,
      WebScriptSource(WebString::FromUtf8(
          "window._allowedEvents = [];"
          "window.addEventListener('storage', e => {"
          "  window._allowedEvents.push(e.key + ':' + "
          "      (e.storageArea === window.localStorage ? 'local' : "
          "       e.storageArea === null ? 'null' : 'other'));"
          "});")),
      BackForwardCacheAware::kAllow);
  web_frame->ExecuteScriptInIsolatedWorld(
      kWorldWithoutStorageAccessId,
      WebScriptSource(WebString::FromUtf8(
          "window._blockedEvents = [];"
          "window.addEventListener('storage', e => "
          "    window._blockedEvents.push(e.key));"
          "window.onstorage = e => "
          "    window._blockedEvents.push('on:' + e.key);")),
      BackForwardCacheAware::kAllow);

  // Dispatch both a StorageEvent carrying `storageArea: localStorage` and one
  // with `storageArea: null`. Neither should reach the restricted world.
  web_frame->ExecuteScript(WebScriptSource(WebString::FromUtf8(
      "window.dispatchEvent(new StorageEvent('storage', "
      "    {key: 'k', newValue: 'v', storageArea: window.localStorage}));"
      "window.dispatchEvent(new StorageEvent('storage', "
      "    {key: 'k2', newValue: 'v2'}));")));

  v8::Local<v8::Value> main_result = web_frame->ExecuteScriptAndReturnValue(
      WebScriptSource(WebString::FromUtf8("window._mainEvents.join(',')")));
  ASSERT_TRUE(main_result->IsString());
  EXPECT_EQ(ToCoreString(isolate, main_result.As<v8::String>()),
            "k:local,k2:null");

  v8::Local<v8::Value> allowed_result =
      web_frame->ExecuteScriptInIsolatedWorldAndReturnValue(
          kWorldWithStorageAccessId,
          WebScriptSource(
              WebString::FromUtf8("window._allowedEvents.join(',')")),
          BackForwardCacheAware::kAllow);
  ASSERT_TRUE(allowed_result->IsString());
  EXPECT_EQ(ToCoreString(isolate, allowed_result.As<v8::String>()),
            "k:local,k2:null");

  v8::Local<v8::Value> blocked_result =
      web_frame->ExecuteScriptInIsolatedWorldAndReturnValue(
          kWorldWithoutStorageAccessId,
          WebScriptSource(
              WebString::FromUtf8("window._blockedEvents.join(',')")),
          BackForwardCacheAware::kAllow);
  ASSERT_TRUE(blocked_result->IsString());
  EXPECT_EQ(ToCoreString(isolate, blocked_result.As<v8::String>()), "");
}

}  // namespace
}  // namespace blink

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_distiller/content/renderer/distiller_native_javascript.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "components/web_distiller/content/common/mojom/distiller_javascript_service.mojom.h"
#include "components/web_distiller/core/distilled_page_prefs.h"
#include "components/web_distiller/core/mojom/distilled_page_prefs.mojom.h"
#include "content/public/renderer/render_frame.h"
#include "content/public/test/render_view_test.h"
#include "gin/converter.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "v8/include/v8.h"

namespace web_distiller {
namespace {

using ::testing::ElementsAre;
using ::testing::FloatNear;
using ::testing::IsEmpty;

class FakeDistillerJavaScriptService
    : public mojom::DistillerJavaScriptService {
 public:
  FakeDistillerJavaScriptService() = default;
  ~FakeDistillerJavaScriptService() override = default;

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    ++bind_count_;
    receiver_.reset();
    receiver_.Bind(mojo::PendingReceiver<mojom::DistillerJavaScriptService>(
        std::move(handle)));
  }

  void HandleDistillerOpenSettingsCall() override { ++open_settings_count_; }

  void HandleStoreThemePref(mojom::Theme theme) override {
    stored_themes_.push_back(theme);
  }

  void HandleStoreFontFamilyPref(mojom::FontFamily font_family) override {
    stored_font_families_.push_back(font_family);
  }

  void HandleStoreFontScalingPref(float font_scale) override {
    stored_font_scales_.push_back(font_scale);
  }

  void FlushForTesting() {
    if (receiver_.is_bound()) {
      receiver_.FlushForTesting();
    }
  }

  int bind_count() const { return bind_count_; }
  int open_settings_count() const { return open_settings_count_; }
  const std::vector<mojom::Theme>& stored_themes() const {
    return stored_themes_;
  }
  const std::vector<mojom::FontFamily>& stored_font_families() const {
    return stored_font_families_;
  }
  const std::vector<float>& stored_font_scales() const {
    return stored_font_scales_;
  }

 private:
  int bind_count_ = 0;
  int open_settings_count_ = 0;
  std::vector<mojom::Theme> stored_themes_;
  std::vector<mojom::FontFamily> stored_font_families_;
  std::vector<float> stored_font_scales_;
  mojo::Receiver<mojom::DistillerJavaScriptService> receiver_{this};
};

class DistillerNativeJavaScriptTest : public content::RenderViewTest {
 public:
  void SetUp() override {
    content::RenderViewTest::SetUp();
    GetMainRenderFrame()->GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::DistillerJavaScriptService::Name_,
        base::BindRepeating(&FakeDistillerJavaScriptService::Bind,
                            base::Unretained(&fake_service_)));
    LoadHTML("<html></html>");
    native_js_ =
        std::make_unique<DistillerNativeJavaScript>(GetMainRenderFrame());
  }

  void TearDown() override {
    native_js_.reset();
    GetMainRenderFrame()->GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::DistillerJavaScriptService::Name_, {});
    content::RenderViewTest::TearDown();
  }

 protected:
  void InstallNativeJavaScript() {
    v8::Isolate* isolate = Isolate();
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Context> context = GetMainFrame()->MainWorldScriptContext();
    v8::MicrotasksScope microtasks_scope(
        context, v8::MicrotasksScope::kDoNotRunMicrotasks);
    native_js_->AddJavaScriptObjectToFrame(context);
  }

  void FlushMojo() { fake_service_.FlushForTesting(); }

  FakeDistillerJavaScriptService fake_service_;
  std::unique_ptr<DistillerNativeJavaScript> native_js_;
};

TEST_F(DistillerNativeJavaScriptTest, GetOrCreateCreatesWhenAbsent) {
  v8::Isolate* isolate = Isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = GetMainFrame()->MainWorldScriptContext();
  v8::Context::Scope context_scope(context);
  v8::MicrotasksScope microtasks_scope(
      context, v8::MicrotasksScope::kDoNotRunMicrotasks);

  int is_undefined = 0;
  ASSERT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"typeof window.distiller === 'undefined' ? 1 : 0", &is_undefined));
  EXPECT_EQ(is_undefined, 1);

  v8::Local<v8::Object> obj = GetOrCreateDistillerObject(isolate, context);
  ASSERT_FALSE(obj.IsEmpty());

  v8::Local<v8::Value> global_distiller;
  ASSERT_TRUE(context->Global()
                  ->Get(context, gin::StringToV8(isolate, "distiller"))
                  .ToLocal(&global_distiller));
  EXPECT_TRUE(global_distiller->StrictEquals(obj));
}

TEST_F(DistillerNativeJavaScriptTest, GetOrCreateReplacesNonObjectValues) {
  v8::Isolate* isolate = Isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = GetMainFrame()->MainWorldScriptContext();
  v8::Context::Scope context_scope(context);
  v8::MicrotasksScope microtasks_scope(
      context, v8::MicrotasksScope::kDoNotRunMicrotasks);

  for (const char* init_js :
       {"window.distiller = 42;", "window.distiller = 'not-an-object';"}) {
    SCOPED_TRACE(init_js);
    ExecuteJavaScriptForTests(init_js);

    v8::Local<v8::Object> obj = GetOrCreateDistillerObject(isolate, context);
    ASSERT_FALSE(obj.IsEmpty());
    EXPECT_TRUE(obj->IsObject());

    v8::Local<v8::Value> global_distiller;
    ASSERT_TRUE(context->Global()
                    ->Get(context, gin::StringToV8(isolate, "distiller"))
                    .ToLocal(&global_distiller));
    EXPECT_TRUE(global_distiller->StrictEquals(obj));
  }
}

TEST_F(DistillerNativeJavaScriptTest,
       GetOrCreatePreservesExistingObjectAndProperties) {
  v8::Isolate* isolate = Isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = GetMainFrame()->MainWorldScriptContext();
  v8::Context::Scope context_scope(context);
  v8::MicrotasksScope microtasks_scope(
      context, v8::MicrotasksScope::kDoNotRunMicrotasks);

  ExecuteJavaScriptForTests("window.distiller = { existingProp: 123 };");

  v8::Local<v8::Object> obj = GetOrCreateDistillerObject(isolate, context);
  ASSERT_FALSE(obj.IsEmpty());

  v8::Local<v8::Value> prop_value;
  ASSERT_TRUE(obj->Get(context, gin::StringToV8(isolate, "existingProp"))
                  .ToLocal(&prop_value));
  ASSERT_TRUE(prop_value->IsInt32());
  EXPECT_EQ(prop_value.As<v8::Int32>()->Value(), 123);
}

TEST_F(DistillerNativeJavaScriptTest, EmptyContextNoOpsWithoutConnectingMojo) {
  native_js_->AddJavaScriptObjectToFrame(v8::Local<v8::Context>());
  FlushMojo();

  EXPECT_EQ(fake_service_.bind_count(), 0);
  int is_undefined = 0;
  ASSERT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"typeof window.distiller === 'undefined' ? 1 : 0", &is_undefined));
  EXPECT_EQ(is_undefined, 1);
}

TEST_F(DistillerNativeJavaScriptTest,
       StoreThemePrefForwardsValidAndDropsInvalid) {
  InstallNativeJavaScript();

  ExecuteJavaScriptForTests(R"(
    window.distiller.storeThemePref(0);
    window.distiller.storeThemePref(1);
    window.distiller.storeThemePref(2);
    window.distiller.storeThemePref(-1);
    window.distiller.storeThemePref(999);
  )");
  FlushMojo();

  EXPECT_THAT(fake_service_.stored_themes(),
              ElementsAre(mojom::Theme::kLight, mojom::Theme::kDark,
                          mojom::Theme::kSepia));
}

TEST_F(DistillerNativeJavaScriptTest,
       StoreFontFamilyPrefForwardsValidAndDropsInvalid) {
  InstallNativeJavaScript();

  ExecuteJavaScriptForTests(R"(
    window.distiller.storeFontFamilyPref(0);
    window.distiller.storeFontFamilyPref(1);
    window.distiller.storeFontFamilyPref(2);
    window.distiller.storeFontFamilyPref(3);
    window.distiller.storeFontFamilyPref(-1);
    window.distiller.storeFontFamilyPref(999);
  )");
  FlushMojo();

  EXPECT_THAT(
      fake_service_.stored_font_families(),
      ElementsAre(mojom::FontFamily::kSansSerif, mojom::FontFamily::kSerif,
                  mojom::FontFamily::kMonospace, mojom::FontFamily::kLexend));
}

TEST_F(DistillerNativeJavaScriptTest,
       StoreFontScalingPrefForwardsValidAndDropsInvalid) {
  InstallNativeJavaScript();

  ExecuteJavaScriptForTests(R"(
    window.distiller.storeFontScalingPref(0.5);
    window.distiller.storeFontScalingPref(1.5);
    window.distiller.storeFontScalingPref(3.0);
    window.distiller.storeFontScalingPref(0.49);
    window.distiller.storeFontScalingPref(3.01);
    window.distiller.storeFontScalingPref(NaN);
    window.distiller.storeFontScalingPref(Infinity);
    window.distiller.storeFontScalingPref(-Infinity);
  )");
  FlushMojo();

  EXPECT_THAT(
      fake_service_.stored_font_scales(),
      ElementsAre(FloatNear(kMinFontScale, 1.0e-5f), FloatNear(1.5f, 1.0e-5f),
                  FloatNear(kMaxFontScale, 1.0e-5f)));
}

TEST_F(DistillerNativeJavaScriptTest,
       OpenSettingsInvokesMojoWhileAliveAndNoOpsAfterDestroy) {
  InstallNativeJavaScript();

  ExecuteJavaScriptForTests("window.distiller.openSettings();");
  FlushMojo();
  EXPECT_EQ(fake_service_.open_settings_count(), 1);

  native_js_.reset();

  ExecuteJavaScriptForTests(R"(
    window.distiller.openSettings();
    window.distiller.storeThemePref(0);
    window.distiller.storeFontFamilyPref(0);
    window.distiller.storeFontScalingPref(1.0);
  )");
  FlushMojo();

  EXPECT_EQ(fake_service_.open_settings_count(), 1);
  EXPECT_THAT(fake_service_.stored_themes(), IsEmpty());
  EXPECT_THAT(fake_service_.stored_font_families(), IsEmpty());
  EXPECT_THAT(fake_service_.stored_font_scales(), IsEmpty());
}

}  // namespace
}  // namespace web_distiller

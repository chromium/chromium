// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/dev_tools_host.h"

#include <optional>

#include "base/values.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/context_menu_data/context_menu_data.h"
#include "third_party/blink/public/common/context_menu_data/menu_item_info.h"
#include "third_party/blink/public/common/metrics/document_update_reason.h"
#include "third_party/blink/public/web/web_frame_widget.h"
#include "third_party/blink/renderer/bindings/core/v8/to_v8_traits.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dev_tools_host.h"
#include "third_party/blink/renderer/core/exported/web_view_impl.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/web_frame_widget_impl.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/inspector/inspector_frontend_client.h"
#include "third_party/blink/renderer/core/page/context_menu_controller.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/size.h"
#include "v8/include/v8.h"

namespace blink {
namespace {

class StubInspectorFrontendClient final
    : public GarbageCollected<StubInspectorFrontendClient>,
      public InspectorFrontendClient {
 public:
  void SendMessageToEmbedder(base::DictValue) override {}

  void Trace(Visitor* visitor) const override {
    InspectorFrontendClient::Trace(visitor);
  }
};

class ContextMenuTestWebFrameClient final
    : public frame_test_helpers::TestWebFrameClient {
 public:
  void UpdateContextMenuDataForTesting(
      const ContextMenuData& data,
      const std::optional<gfx::Point>& /*host_context_menu_location*/)
      override {
    context_menu_data_ = data;
    ++show_context_menu_count_;
  }

  const ContextMenuData& GetContextMenuData() const {
    return context_menu_data_;
  }

  int show_context_menu_count() const { return show_context_menu_count_; }

 private:
  ContextMenuData context_menu_data_;
  int show_context_menu_count_ = 0;
};

}  // namespace

class DevToolsHostTest : public testing::Test {
 public:
  void SetUp() override {
    web_view_helper_.Initialize(&web_frame_client_);

    WebLocalFrameImpl* local_main_frame = web_view_helper_.LocalMainFrame();
    local_main_frame->ViewImpl()->MainFrameViewWidget()->Resize(
        gfx::Size(640, 480));
    local_main_frame->ViewImpl()->MainFrameWidget()->UpdateAllLifecyclePhases(
        DocumentUpdateReason::kTest);
    frame_test_helpers::LoadHTMLString(
        local_main_frame, "<!DOCTYPE html><body>DevToolsHost test</body>",
        url_test_helpers::ToKURL("https://example.com/"));

    LocalFrame* frame = local_main_frame->GetFrame();
    client_ = MakeGarbageCollected<StubInspectorFrontendClient>();
    host_ = MakeGarbageCollected<DevToolsHost>(client_.Get(), frame);

    ScriptState* script_state = ToScriptStateForMainWorld(frame);
    ASSERT_TRUE(script_state);
    ASSERT_TRUE(script_state->ContextIsValid());

    v8::Isolate* isolate = script_state->GetIsolate();
    v8::HandleScope handle_scope(isolate);
    ScriptState::Scope scope(script_state);
    v8::Local<v8::Context> context = script_state->GetContext();
    v8::MicrotasksScope microtasks_scope(
        context, v8::MicrotasksScope::kDoNotRunMicrotasks);
    v8::Local<v8::Value> devtools_host_obj =
        ToV8Traits<DevToolsHost>::ToV8(script_state, host_.Get());
    ASSERT_FALSE(devtools_host_obj.IsEmpty());
    ASSERT_TRUE(context->Global()
                    ->Set(context, V8AtomicString(isolate, "DevToolsHost"),
                          devtools_host_obj)
                    .FromMaybe(false));
  }

  void TearDown() override {
    if (web_view_helper_.GetWebView()) {
      if (Page* page = web_view_helper_.GetWebView()->GetPage()) {
        page->GetContextMenuController().ClearContextMenu();
      }
    }
    if (host_) {
      host_->DisconnectClient();
      host_.Clear();
    }
    client_.Clear();
    web_view_helper_.Reset();
    url_test_helpers::UnregisterAllURLsAndClearMemoryCache();
  }

 protected:
  String Eval(StringView source) {
    ScriptState* script_state = ToScriptStateForMainWorld(
        web_view_helper_.LocalMainFrame()->GetFrame());
    if (!script_state || !script_state->ContextIsValid()) {
      return "missing-script-state";
    }
    v8::Isolate* isolate = script_state->GetIsolate();
    v8::HandleScope handle_scope(isolate);
    ScriptState::Scope context_scope(script_state);
    v8::Local<v8::Context> context = script_state->GetContext();
    v8::MicrotasksScope microtasks_scope(
        context, v8::MicrotasksScope::kDoNotRunMicrotasks);
    v8::TryCatch try_catch(isolate);
    v8::Local<v8::Script> script;
    v8::Local<v8::Value> result;
    if (!v8::Script::Compile(context, V8String(isolate, source))
             .ToLocal(&script) ||
        !script->Run(context).ToLocal(&result)) {
      v8::Local<v8::Message> message = try_catch.Message();
      return StrCat(
          {"exception: ", message.IsEmpty()
                              ? String("unknown")
                              : ToCoreString(isolate, message->Get())});
    }
    v8::Local<v8::String> string;
    if (!result->ToString(context).ToLocal(&string)) {
      return "exception: toString failed";
    }
    return ToCoreString(isolate, string);
  }

  void ExpectShowContextMenuTypeError(const char* items_js) {
    SCOPED_TRACE(items_js);
    EXPECT_EQ(
        "TypeError",
        Eval(StrCat(
            {"(() => { try { DevToolsHost.showContextMenuAtPoint(1.1, 2.2, ",
             items_js,
             "); return 'no-throw'; } catch (e) { return e instanceof "
             "TypeError ? 'TypeError' : String(e); } })()"})));
  }

  ContextMenuController& GetContextMenuController() {
    return web_view_helper_.GetWebView()->GetPage()->GetContextMenuController();
  }

  const ContextMenuTestWebFrameClient& GetWebFrameClient() const {
    return web_frame_client_;
  }

 private:
  test::TaskEnvironment task_environment_;
  ContextMenuTestWebFrameClient web_frame_client_;
  frame_test_helpers::WebViewHelper web_view_helper_;
  Persistent<StubInspectorFrontendClient> client_;
  Persistent<DevToolsHost> host_;
};

TEST_F(DevToolsHostTest, ShowContextMenuAtPointRejectsInvalidArgumentTypes) {
  for (const char* invalid_items : {
           "[0x41414141]",
           "0x41414141",
           "[{id: 1, label: 'Missing required type'}]",
           "[{type: 'subMenu', label: 'Sub', subItems: [0x41414141]}]",
           "[{type: 'item', id: -1, label: 'Negative id'}]",
           "[{type: 'item', id: 70000, label: 'Out of uint16 range'}]",
       }) {
    ExpectShowContextMenuTypeError(invalid_items);
  }

  EXPECT_EQ(0, GetWebFrameClient().show_context_menu_count());
}

TEST_F(DevToolsHostTest, ShowContextMenuAtPointPopulatesItemsAndDispatches) {
  EXPECT_EQ("ok", Eval(R"JS(
    window.selectedActions = [];
    window.clearedCount = 0;
    window.DevToolsAPI = {
      contextMenuItemSelected(action) { window.selectedActions.push(action); },
      contextMenuCleared() { window.clearedCount++; },
    };
    DevToolsHost.showContextMenuAtPoint(
        1.1, 2.2,
        [
          {
            type: 'item',
            id: 1,
            label: 'Save & Export',
            featureName: 'feature-a',
            isExperimentalFeature: true,
            enabled: false,
            accelerator: {keyCode: 65, modifiers: 2},
            isDevToolsPerformanceMenuItem: true,
          },
          {
            type: 'checkbox',
            id: 2,
            label: 'Checked',
            checked: true,
          },
          {type: 'separator'},
          {
            type: 'subMenu',
            label: 'More & Options',
            featureName: 'sub-feature',
            subItems: [{type: 'item', id: 3, label: 'Nested'}],
          },
        ],
        document);
    'ok';
  )JS"));

  EXPECT_EQ(1, GetWebFrameClient().show_context_menu_count());
  const ContextMenuData& data = GetWebFrameClient().GetContextMenuData();
  EXPECT_EQ(gfx::Point(1, 2), data.mouse_position);
  ASSERT_EQ(4u, data.custom_items.size());

  const MenuItemInfo& item = data.custom_items[0];
  EXPECT_EQ(MenuItemInfo::kOption, item.type);
  EXPECT_EQ(u"Save && Export", item.label);
  EXPECT_EQ(u"feature-a", item.feature_name);
  EXPECT_TRUE(item.is_experimental_feature);
  EXPECT_FALSE(item.enabled);
  EXPECT_EQ(1u, item.action);
  ASSERT_TRUE(item.accelerator.has_value());
  EXPECT_EQ(65, item.accelerator->key_code);
  EXPECT_EQ(2, item.accelerator->modifiers);
  EXPECT_TRUE(item.force_show_accelerator_for_item);

  const MenuItemInfo& checkbox = data.custom_items[1];
  EXPECT_EQ(MenuItemInfo::kCheckableOption, checkbox.type);
  EXPECT_EQ(u"Checked", checkbox.label);
  EXPECT_TRUE(checkbox.enabled);
  EXPECT_TRUE(checkbox.checked);
  EXPECT_EQ(2u, checkbox.action);

  const MenuItemInfo& separator = data.custom_items[2];
  EXPECT_EQ(MenuItemInfo::kSeparator, separator.type);
  EXPECT_TRUE(separator.enabled);
  EXPECT_EQ(1000u, separator.action);

  const MenuItemInfo& submenu = data.custom_items[3];
  EXPECT_EQ(MenuItemInfo::kSubMenu, submenu.type);
  EXPECT_EQ(u"More && Options", submenu.label);
  EXPECT_EQ(u"sub-feature", submenu.feature_name);
  EXPECT_TRUE(submenu.enabled);
  EXPECT_EQ(1000u, submenu.action);
  ASSERT_EQ(1u, submenu.sub_menu_items.size());
  EXPECT_EQ(MenuItemInfo::kOption, submenu.sub_menu_items[0].type);
  EXPECT_EQ(u"Nested", submenu.sub_menu_items[0].label);
  EXPECT_EQ(3u, submenu.sub_menu_items[0].action);

  GetContextMenuController().CustomContextMenuItemSelected(3);
  EXPECT_EQ(
      "3:1",
      Eval("`${window.selectedActions.join(',')}:${window.clearedCount}`"));
}

TEST_F(DevToolsHostTest, ShowContextMenuAtPointDropsItemsWithInvalidAction) {
  EXPECT_EQ("ok", Eval(R"JS(
    window.selectedActions = [];
    window.clearedCount = 0;
    window.DevToolsAPI = {
      contextMenuItemSelected(action) { window.selectedActions.push(action); },
      contextMenuCleared() { window.clearedCount++; },
    };
    DevToolsHost.showContextMenuAtPoint(
        1.1, 2.2, [{type: 'item', label: 'Missing id'}]);
    'ok';
  )JS"));
  EXPECT_EQ(1, GetWebFrameClient().show_context_menu_count());
  EXPECT_TRUE(GetWebFrameClient().GetContextMenuData().custom_items.empty());

  EXPECT_EQ("ok", Eval(R"JS(
    DevToolsHost.showContextMenuAtPoint(
        1.1, 2.2, [{type: 'item', id: 1000, label: 'Action equals max'}]);
    'ok';
  )JS"));
  EXPECT_EQ(2, GetWebFrameClient().show_context_menu_count());
  EXPECT_TRUE(GetWebFrameClient().GetContextMenuData().custom_items.empty());
  EXPECT_EQ("1", Eval("String(window.clearedCount)"));

  GetContextMenuController().CustomContextMenuItemSelected(1000);
  EXPECT_EQ(
      ":2",
      Eval("`${window.selectedActions.join(',')}:${window.clearedCount}`"));
}

}  // namespace blink

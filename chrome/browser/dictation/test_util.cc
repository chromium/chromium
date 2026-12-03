// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dictation/test_util.h"

#include "base/functional/bind.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/dictation/dictation_keyed_service.h"
#include "chrome/browser/dictation/dictation_multiplexer.h"
#include "chrome/browser/dictation/features.h"
#include "chrome/browser/dictation/hotkey_manager.h"
#include "chrome/browser/dictation/listener_stream_provider.h"
#include "chrome/browser/dictation/session_controller.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_paths.h"
#include "components/input/native_web_keyboard_event.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/browsertest_util.h"
#include "extensions/browser/extension_registry_test_helper.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes.h"

namespace dictation {

TargetDetails EmptyTarget() {
  return TargetDetails(content::GlobalDOMNodeId(), /*richly_editable=*/false);
}

TargetDetails DefaultInPageTarget(content::WebContents* web_contents) {
  return TargetDetails(
      content::GlobalDOMNodeId{
          web_contents->GetPrimaryMainFrame()->GetWeakDocumentPtr()},
      /*richly_editable=*/false);
}

base::test::ScopedFeatureList CreateEnablingFeatureList() {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kDictation,
        {{"use_component_extension", "false"},
         {"auto_session_end_delay", "0ms"}}}},
      {});
  return feature_list;
}

const extensions::Extension* LoadTestExtensionInManualMode(Profile* profile) {
  extensions::ExtensionRegistryTestHelper observer(
      std::string(kDictationTestExtensionId).c_str(), profile);
  base::FilePath test_data_dir;
  EXPECT_TRUE(base::PathService::Get(chrome::DIR_TEST_DATA, &test_data_dir));
  base::FilePath extension_path =
      test_data_dir.AppendASCII("extensions").AppendASCII("dictation");
  extensions::ChromeTestExtensionLoader loader(profile);
  const extensions::Extension* ext = loader.LoadExtension(extension_path).get();
  EXPECT_TRUE(ext);
  EXPECT_EQ(ext->id(), kDictationTestExtensionId);
  observer.WaitForServiceWorkerStart();

  std::string script = R"JS(
    (async function() {
      await chrome.storage.local.set({manualTest: true});
      chrome.test.sendScriptResult('ready');
    })();
  )JS";

  base::Value result =
      extensions::browsertest_util::ExecuteScriptInBackgroundPage(
          profile, std::string(kDictationTestExtensionId), script);
  EXPECT_EQ("ready", result);

  return ext;
}

void ExtensionSendTranscriptUpdate(
    Profile* profile,
    DictationMultiplexer::StreamId stream_id,
    extensions::api::dictation_private::TranscriptionType type,
    std::string_view data) {
  std::string script = content::JsReplace(
      R"JS(
    (async function() {
      try {
        await chrome.dictationPrivate.updateTranscription({
          streamId: $1,
          type: $2,
          data: $3
        });
        chrome.test.sendScriptResult('success');
      } catch (e) {
        chrome.test.sendScriptResult('error: ' + e.message);
      }
    })();
  )JS",
      stream_id.value(), extensions::api::dictation_private::ToString(type),
      data);

  base::Value result =
      extensions::browsertest_util::ExecuteScriptInBackgroundPage(
          profile, std::string(kDictationTestExtensionId), script);
  CHECK_EQ("success", result.GetString());
}

void ExtensionSendStreamStateUpdate(
    Profile* profile,
    DictationMultiplexer::StreamId stream_id,
    extensions::api::dictation_private::StreamState state,
    std::optional<int> error_code) {
  base::DictValue details;
  details.Set("streamId", stream_id.value());
  details.Set("state", extensions::api::dictation_private::ToString(state));
  if (error_code.has_value()) {
    details.Set("errorCode", *error_code);
  }

  std::string script = content::JsReplace(
      R"JS(
    (async function() {
      try {
        await chrome.dictationPrivate.setStreamState($1);
        chrome.test.sendScriptResult('success');
      } catch (e) {
        chrome.test.sendScriptResult('error: ' + e.message);
      }
    })();
      )JS",
      std::move(details));

  base::Value result =
      extensions::browsertest_util::ExecuteScriptInBackgroundPage(
          profile, std::string(kDictationTestExtensionId), script);
  CHECK_EQ("success", result.GetString());
}

void ExtensionWaitForStreamStart(Profile* profile,
                                 DictationMultiplexer::StreamId stream_id) {
  std::string script = content::JsReplace(
      R"JS(
    (async function() {
      try {
        await globalThis.waitForStreamStart($1);
        chrome.test.sendScriptResult('success');
      } catch (e) {
        chrome.test.sendScriptResult('error: ' + e.message);
      }
    })();
      )JS",
      stream_id.value());

  base::Value result =
      extensions::browsertest_util::ExecuteScriptInBackgroundPage(
          profile, std::string(kDictationTestExtensionId), script);
  CHECK_EQ("success", result.GetString());
}

void ExtensionWaitForStreamEnd(Profile* profile,
                               DictationMultiplexer::StreamId stream_id) {
  std::string script = content::JsReplace(
      R"JS(
    (async function() {
      try {
        await globalThis.waitForStreamEnd($1);
        chrome.test.sendScriptResult('success');
      } catch (e) {
        chrome.test.sendScriptResult('error: ' + e.message);
      }
    })();
      )JS",
      stream_id.value());

  base::Value result =
      extensions::browsertest_util::ExecuteScriptInBackgroundPage(
          profile, std::string(kDictationTestExtensionId), script);
  CHECK_EQ("success", result.GetString());
}

namespace {

std::optional<DictationContext> ParseDictationContext(
    const base::DictValue& dict) {
  if (!dict.FindBool("hasContext").value_or(false)) {
    return std::nullopt;
  }

  DictationContext context;

  const std::string* editable_content = dict.FindString("editableContent");
  if (editable_content) {
    context.editable_content = *editable_content;
  }

  const std::string* inner_text = dict.FindString("innerText");
  if (inner_text) {
    context.inner_text = *inner_text;
  }

  const base::ListValue* apc_bytes = dict.FindList("annotatedPageContent");
  if (apc_bytes) {
    optimization_guide::proto::AnnotatedPageContent apc_proto;
    std::vector<uint8_t> bytes;
    bytes.reserve(apc_bytes->size());
    for (const auto& val : *apc_bytes) {
      CHECK(val.is_int());
      bytes.push_back(static_cast<uint8_t>(val.GetInt()));
    }
    CHECK(apc_proto.ParseFromArray(bytes.data(), bytes.size()));
    context.annotated_page_content = std::move(apc_proto);
  }

  return context;
}

}  // namespace

std::optional<DictationContext> ExtensionGetStartStreamDetails(
    Profile* profile,
    DictationMultiplexer::StreamId stream_id) {
  std::string script = content::JsReplace(
      R"JS(
    (async function() {
      try {
        const details = await globalThis.waitForStreamStart($1);
        const result = {
          success: true,
          hasContext: details.context !== undefined
        };
        const context = details.context;
        if (context) {
          if (context.annotatedPageContent) {
            result.annotatedPageContent =
                Array.from(new Uint8Array(context.annotatedPageContent));
          }
          if (context.innerText !== undefined) {
            result.innerText = context.innerText;
          }
          if (context.editableContent !== undefined) {
            result.editableContent = context.editableContent;
          }
        }
        chrome.test.sendScriptResult(result);
      } catch (e) {
        chrome.test.sendScriptResult({ success: false, error: e.message });
      }
    })();
      )JS",
      stream_id.value());

  base::Value result_value =
      extensions::browsertest_util::ExecuteScriptInBackgroundPage(
          profile, std::string(kDictationTestExtensionId), script);

  CHECK(result_value.is_dict())
      << "Expected dictionary result, got: " << result_value;
  const base::DictValue& dict = result_value.GetDict();
  CHECK(dict.FindBool("success").value_or(false))
      << "Failed to get dictation context: " << *dict.FindString("error");

  return ParseDictationContext(dict);
}

DictationContext ExtensionGetUpdatedContext(
    Profile* profile,
    DictationMultiplexer::StreamId stream_id) {
  std::string script = content::JsReplace(
      R"JS(
    (async function() {
      try {
        const details = await globalThis.waitForContextUpdate($1);
        const result = {
          success: true,
          hasContext: true
        };
        const context = details.context;
        if (context.annotatedPageContent) {
          result.annotatedPageContent =
              Array.from(new Uint8Array(context.annotatedPageContent));
        }
        if (context.innerText !== undefined) {
          result.innerText = context.innerText;
        }
        if (context.editableContent !== undefined) {
          result.editableContent = context.editableContent;
        }
        chrome.test.sendScriptResult(result);
      } catch (e) {
        chrome.test.sendScriptResult({ success: false, error: e.message });
      }
    })();
      )JS",
      stream_id.value());

  base::Value result_value =
      extensions::browsertest_util::ExecuteScriptInBackgroundPage(
          profile, std::string(kDictationTestExtensionId), script);

  CHECK(result_value.is_dict())
      << "Expected dictionary result, got: " << result_value;
  const base::DictValue& dict = result_value.GetDict();
  CHECK(dict.FindBool("success").value_or(false))
      << "Failed to get dictation context: " << *dict.FindString("error");

  std::optional<DictationContext> context = ParseDictationContext(dict);
  CHECK(context.has_value());
  return std::move(*context);
}

std::string GetEditableExpectedText(content::RenderFrameHost* render_frame_host,
                                    std::string_view selector,
                                    std::string_view expected) {
  std::string last_seen_string;
  EXPECT_TRUE(base::test::RunUntil([&]() {
    last_seen_string =
        content::EvalJs(render_frame_host,
                        content::JsReplace(
                            "const el = document.querySelector($1);"
                            "el.isContentEditable ? el.innerText : el.value;",
                            selector))
            .ExtractString();
    return last_seen_string == expected;
  }));

  return last_seen_string;
}

DictationMultiplexer::StreamId GetAttachedStreamIdForTesting(
    const SessionController& controller) {
  const auto* provider = static_cast<const ListenerStreamProvider*>(
      controller.attached_stream_provider());
  CHECK(provider);
  return provider->stream_id_for_testing();
}

using ::testing::_;

MockStreamProvider::MockStreamProvider() = default;
MockStreamProvider::~MockStreamProvider() = default;

MockSessionUi::MockSessionUi() = default;
MockSessionUi::~MockSessionUi() = default;

bool MockSessionUi::ShouldShowTabIndicator() const {
  return should_show_tab_indicator_;
}

bool MockSessionUi::ShouldRegisterGlobalHotkey() const {
  return should_register_global_hotkey_;
}

base::TimeDelta MockSessionUi::GetAutoSessionEndDelay() const {
  return kAutoSessionEndDelay.Get();
}

MockSessionControllerDelegate::MockSessionControllerDelegate() {
  ON_CALL(*this, CreateUi(_)).WillByDefault([]() {
    return std::make_unique<testing::NiceMock<MockSessionUi>>();
  });
  ON_CALL(*this, CreateStreamProvider(_)).WillByDefault([]() {
    return std::make_unique<testing::NiceMock<MockStreamProvider>>();
  });
  ON_CALL(*this, BindWakeLockProvider(_))
      .WillByDefault(
          [this](
              mojo::PendingReceiver<device::mojom::WakeLockProvider> receiver) {
            wake_lock_provider_.BindReceiver(std::move(receiver));
          });
}
MockSessionControllerDelegate::~MockSessionControllerDelegate() = default;

MockDictationKeyedService::MockDictationKeyedService(Profile* profile)
    : DictationKeyedService(profile) {}
MockDictationKeyedService::~MockDictationKeyedService() = default;

std::unique_ptr<StreamProvider> MockDictationKeyedService::CreateStreamProvider(
    SessionController& controller) const {
  if (use_real_stream_provider_) {
    return DictationKeyedService::CreateStreamProvider(controller);
  }
  return std::make_unique<testing::NiceMock<MockStreamProvider>>();
}
std::unique_ptr<SessionUi> MockDictationKeyedService::CreateUi(
    SessionController& controller) const {
  if (controller.params().ui_factory) {
    return DictationKeyedService::CreateUi(controller);
  }
  auto mock_ui = std::make_unique<testing::NiceMock<MockSessionUi>>();
  mock_ui->set_show_reviewing_page_status(ConsumeShowReviewingPageStatus());
  mock_ui->set_should_show_tab_indicator(ui_show_tab_indicator_);
  mock_ui->set_should_register_global_hotkey(ui_register_global_hotkey_);
  return mock_ui;
}
void MockDictationKeyedService::BindWakeLockProvider(
    mojo::PendingReceiver<device::mojom::WakeLockProvider> receiver) {
  wake_lock_provider_.BindReceiver(std::move(receiver));
}

FakeGlobalAcceleratorListener::FakeGlobalAcceleratorListener() = default;
FakeGlobalAcceleratorListener::~FakeGlobalAcceleratorListener() = default;

void FakeGlobalAcceleratorListener::Press(const ui::Accelerator& accelerator) {
  NotifyKeyPressed(accelerator);
}

bool FakeGlobalAcceleratorListener::IsListeningFor(
    const ui::Accelerator& accelerator) const {
  return listening_.contains(accelerator);
}

bool FakeGlobalAcceleratorListener::IsRegistrationHandledExternally() const {
  return handled_externally_;
}

void FakeGlobalAcceleratorListener::StartListening() {}

void FakeGlobalAcceleratorListener::StopListening() {}

bool FakeGlobalAcceleratorListener::StartListeningForAccelerator(
    const ui::Accelerator& accelerator) {
  if (fail_registration_) {
    return false;
  }
  listening_.insert(accelerator);
  return true;
}

void FakeGlobalAcceleratorListener::StopListeningForAccelerator(
    const ui::Accelerator& accelerator) {
  listening_.erase(accelerator);
}

ScopedFakeGlobalAcceleratorListener::ScopedFakeGlobalAcceleratorListener(
    DictationKeyedService& service)
    : service_(service),
      listener_override_(
          HotkeyManager::SetGlobalAcceleratorListenerForTesting(&listener_)) {}

ScopedFakeGlobalAcceleratorListener::~ScopedFakeGlobalAcceleratorListener() {
  // End the session first so that nothing remains registered with
  // `listener_` once the default listener is restored.
  if (SessionController* const controller = service_->session_controller()) {
    controller->EndSessionSynchronously(DictationStreamEndTrigger::kTest);
  }
}

void ForwardEnterKeyPress(content::RenderWidgetHost* widget_host,
                          int modifiers) {
  const ui::DomCode dom_code = (modifiers & blink::WebInputEvent::kIsKeyPad)
                                   ? ui::DomCode::NUMPAD_ENTER
                                   : ui::DomCode::ENTER;
  const base::TimeTicks now = base::TimeTicks::Now();

  input::NativeWebKeyboardEvent key_down(
      blink::WebInputEvent::Type::kRawKeyDown, modifiers, now);
  key_down.windows_key_code = ui::VKEY_RETURN;
  key_down.dom_code = static_cast<int>(dom_code);
  key_down.dom_key = ui::DomKey::ENTER;
  key_down.text[0] = ui::VKEY_RETURN;
  key_down.unmodified_text[0] = ui::VKEY_RETURN;
  key_down.skip_if_unhandled = false;
  widget_host->ForwardKeyboardEvent(key_down);

  input::NativeWebKeyboardEvent char_event(blink::WebInputEvent::Type::kChar,
                                           modifiers, now);
  char_event.windows_key_code = ui::VKEY_RETURN;
  char_event.dom_code = static_cast<int>(dom_code);
  char_event.dom_key = ui::DomKey::ENTER;
  char_event.text[0] = ui::VKEY_RETURN;
  char_event.unmodified_text[0] = ui::VKEY_RETURN;
  char_event.skip_if_unhandled = false;
  widget_host->ForwardKeyboardEvent(char_event);

  input::NativeWebKeyboardEvent key_up(blink::WebInputEvent::Type::kKeyUp,
                                       modifiers, now);
  key_up.windows_key_code = ui::VKEY_RETURN;
  key_up.dom_code = static_cast<int>(dom_code);
  key_up.dom_key = ui::DomKey::ENTER;
  key_up.skip_if_unhandled = false;
  widget_host->ForwardKeyboardEvent(key_up);
}

}  // namespace dictation

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/editing/commands/clipboard_commands.h"

#include <memory>

#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-shared.h"
#include "third_party/blink/public/mojom/webpreferences/web_preferences.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/renderer/core/clipboard/system_clipboard.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/editing/editor.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/editing/selection_template.h"
#include "third_party/blink/renderer/core/editing/set_selection_options.h"
#include "third_party/blink/renderer/core/editing/visible_selection.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/keywords.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/mock_clipboard_host.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "ui/gfx/geometry/size.h"

namespace blink {

namespace {

class ChangeClipboardEventListener final : public NativeEventListener {
 public:
  explicit ChangeClipboardEventListener(
      mojom::blink::ClipboardHost* clipboard_host)
      : clipboard_host_(clipboard_host) {}

  void Invoke(ExecutionContext*, Event*) override {
    clipboard_host_->WriteText("changed");
    clipboard_host_->CommitWrite();
  }

 private:
  raw_ptr<mojom::blink::ClipboardHost> clipboard_host_;
};

class EventCountingListener final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext*, Event*) override { ++event_count_; }
  int EventCount() const { return event_count_; }

 private:
  int event_count_ = 0;
};

void ExpectDefaultPasteResult(const AtomicString* clipboard_change_event_type,
                              const String& expected_html) {
  test::TaskEnvironment task_environment;
  auto page_holder = std::make_unique<DummyPageHolder>(gfx::Size(1, 1));
  LocalFrame& frame = page_holder->GetFrame();

  PageTestBase::MockClipboardHostProvider mock_clipboard_host_provider(
      frame.GetBrowserInterfaceBroker());
  mojom::blink::ClipboardHost* clipboard_host =
      mock_clipboard_host_provider.clipboard_host();

  HTMLElement* body = page_holder->GetDocument().body();
  body->setAttribute(html_names::kContenteditableAttr, keywords::kTrue);
  body->Focus();
  frame.GetDocument()->UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  frame.Selection().SetSelection(
      SelectionInDomTree::Builder().SelectAllChildren(*body).Build(),
      SetSelectionOptions());
  ASSERT_TRUE(
      frame.Selection().ComputeVisibleSelectionInDomTree().IsContentEditable());

  clipboard_host->WriteText("original");
  clipboard_host->CommitWrite();
  test::RunPendingTasks();

  if (clipboard_change_event_type) {
    body->addEventListener(
        *clipboard_change_event_type,
        MakeGarbageCollected<ChangeClipboardEventListener>(clipboard_host));
  }
  auto* before_input_listener = MakeGarbageCollected<EventCountingListener>();
  body->addEventListener(event_type_names::kBeforeinput, before_input_listener);

  frame.GetEditor().ExecuteCommand("Paste");

  EXPECT_EQ(before_input_listener->EventCount(), 1);
  EXPECT_EQ(body->GetInnerHTMLString(), expected_html);
}

}  // namespace

// Paste in kSelection mode (the state ExecutePasteGlobalSelection sets on
// middle-click) must not leak an image planted on the kStandard buffer
// through GetFragmentFromClipboard's image fallback. Without selection-buffer
// support, the global-selection paste command must not paste kStandard.
TEST(ClipboardCommandsPasteTest, PasteInSelectionModeDoesNotLeakStandardImage) {
  ScopedClipboardPasteImageRespectBufferForTest scoped_feature(true);
  test::TaskEnvironment task_environment;
  auto page_holder = std::make_unique<DummyPageHolder>(gfx::Size(1, 1));
  LocalFrame& frame = page_holder->GetFrame();

  PageTestBase::MockClipboardHostProvider mock_clipboard_host_provider(
      frame.GetBrowserInterfaceBroker());

  HTMLElement* body = page_holder->GetDocument().body();
  body->setAttribute(html_names::kContenteditableAttr, keywords::kTrue);
  body->Focus();
  frame.GetDocument()->UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  frame.Selection().SetSelection(
      SelectionInDomTree::Builder().SelectAllChildren(*body).Build(),
      SetSelectionOptions());
  ASSERT_TRUE(
      frame.Selection().ComputeVisibleSelectionInDomTree().IsContentEditable());

  SkBitmap bitmap;
  ASSERT_TRUE(bitmap.tryAllocPixelsFlags(
      SkImageInfo::Make(4, 3, kN32_SkColorType, kOpaque_SkAlphaType), 0));
  mojom::blink::ClipboardHost* clipboard_host =
      mock_clipboard_host_provider.clipboard_host();
  clipboard_host->WriteImage(bitmap);
  clipboard_host->CommitWrite();
  test::RunPendingTasks();

#if BUILDFLAG(IS_OZONE) && !BUILDFLAG(IS_CHROMEOS)
  frame.GetSystemClipboard()->SetSelectionMode(true);
  EXPECT_TRUE(frame.GetSystemClipboard()->IsSelectionMode());
  frame.GetEditor().ExecuteCommand("Paste");
  frame.GetSystemClipboard()->SetSelectionMode(false);
#else
  auto* paste_listener = MakeGarbageCollected<EventCountingListener>();
  body->addEventListener(event_type_names::kPaste, paste_listener);
  // Even Unix editing behavior cannot enable an unsupported clipboard buffer.
  frame.GetSettings()->SetEditingBehaviorType(
      mojom::blink::EditingBehavior::kEditingUnixBehavior);
  EXPECT_FALSE(frame.GetEditor().ExecuteCommand("PasteGlobalSelection"));
  EXPECT_EQ(paste_listener->EventCount(), 0);
#endif

  const String html = body->GetInnerHTMLString();
  EXPECT_FALSE(html.contains("data:image/png")) << html.Utf8();
}

TEST(ClipboardCommandsPasteTest, GlobalSelectionPasteWithUnfocusedSelection) {
  test::TaskEnvironment task_environment;
  auto page_holder = std::make_unique<DummyPageHolder>(gfx::Size(1, 1));
  LocalFrame& frame = page_holder->GetFrame();
  frame.GetSettings()->SetEditingBehaviorType(
      mojom::blink::EditingBehavior::kEditingUnixBehavior);
  frame.GetSettings()->SetSelectionClipboardBufferAvailable(true);
  PageTestBase::MockClipboardHostProvider mock_clipboard_host_provider(
      frame.GetBrowserInterfaceBroker());
  mojom::blink::ClipboardHost* clipboard_host =
      mock_clipboard_host_provider.clipboard_host();
  clipboard_host->WriteText("foo");
  clipboard_host->CommitWrite();
  test::RunPendingTasks();

  HTMLElement* body = page_holder->GetDocument().body();
  body->SetInnerHTMLWithoutTrustedTypes(
      "<div id=editable contenteditable>text</div>"
      "<a id=link href='http://www.example.com/'>link</a>");
  Element* editable =
      page_holder->GetDocument().getElementById(AtomicString("editable"));
  editable->Focus();
  frame.GetDocument()->UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  frame.Selection().SetSelection(
      SelectionInDomTree::Builder().SelectAllChildren(*editable).Build(),
      SetSelectionOptions());
  Element* link =
      page_holder->GetDocument().getElementById(AtomicString("link"));
  link->Focus();
  auto* listener = MakeGarbageCollected<EventCountingListener>();
  body->addEventListener(event_type_names::kPaste, listener);
  const String original_html = body->GetInnerHTMLString();
  const SelectionInDomTree original_selection =
      frame.Selection().GetSelectionInDomTree();

  constexpr bool kSelectionBufferPossible =
      BUILDFLAG(IS_OZONE) && !BUILDFLAG(IS_CHROMEOS);
  EXPECT_EQ(frame.GetEditor().ExecuteCommand("PasteGlobalSelection"),
            kSelectionBufferPossible);
  EXPECT_EQ(listener->EventCount(), kSelectionBufferPossible ? 1 : 0);
  EXPECT_EQ(page_holder->GetDocument().FocusedElement(), link);
  EXPECT_EQ(body->GetInnerHTMLString(), original_html);
  EXPECT_EQ(frame.Selection().GetSelectionInDomTree(), original_selection);
}

TEST(ClipboardCommandsPasteTest,
     GlobalSelectionPasteRejectsNonUnixEditingBehavior) {
  test::TaskEnvironment task_environment;
  auto page_holder = std::make_unique<DummyPageHolder>(gfx::Size(1, 1));
  LocalFrame& frame = page_holder->GetFrame();
  PageTestBase::MockClipboardHostProvider mock_clipboard_host_provider(
      frame.GetBrowserInterfaceBroker());
  auto* listener = MakeGarbageCollected<EventCountingListener>();
  page_holder->GetDocument().body()->addEventListener(event_type_names::kPaste,
                                                      listener);

  for (auto behavior :
       {mojom::blink::EditingBehavior::kEditingWindowsBehavior,
        mojom::blink::EditingBehavior::kEditingMacBehavior,
        mojom::blink::EditingBehavior::kEditingChromeOSBehavior,
        mojom::blink::EditingBehavior::kEditingAndroidBehavior}) {
    frame.GetSettings()->SetEditingBehaviorType(behavior);
    EXPECT_FALSE(frame.GetEditor().ExecuteCommand("PasteGlobalSelection"));
    EXPECT_EQ(listener->EventCount(), 0);
  }
}

TEST(ClipboardCommandsPasteTest,
     DefaultPasteWithoutClipboardChangePastesClipboardContent) {
  ExpectDefaultPasteResult(nullptr, "original");
}

TEST(ClipboardCommandsPasteTest,
     ForeignClipboardChangeDuringPastePreventsDefaultPaste) {
  ExpectDefaultPasteResult(&event_type_names::kPaste, "");
}

TEST(ClipboardCommandsPasteTest,
     ForeignClipboardChangeDuringBeforeInputPreventsDefaultPaste) {
  ExpectDefaultPasteResult(&event_type_names::kBeforeinput, "");
}

TEST(ClipboardCommandsCopyTest, DomWriteRequiresFocusedDocumentUnlessExempt) {
  test::TaskEnvironment task_environment;
  auto page_holder = std::make_unique<DummyPageHolder>(gfx::Size(1, 1));
  LocalFrame& frame = page_holder->GetFrame();
  FocusController& focus_controller =
      page_holder->GetPage().GetFocusController();
  focus_controller.SetActive(true);
  focus_controller.SetFocused(true);
  LocalFrame::NotifyUserActivation(
      &frame, mojom::blink::UserActivationNotificationType::kTest);

  ASSERT_TRUE(LocalFrame::HasTransientUserActivation(&frame));
  EXPECT_TRUE(
      ClipboardCommands::CanWriteClipboard(frame, EditorCommandSource::kDom));

  focus_controller.SetFocused(false);

  // Verify that a webpage can't write to the clipboard when the page is
  // unfocused.
  EXPECT_TRUE(LocalFrame::HasTransientUserActivation(&frame));
  EXPECT_FALSE(
      ClipboardCommands::CanWriteClipboard(frame, EditorCommandSource::kDom));
  EXPECT_TRUE(ClipboardCommands::CanWriteClipboard(
      frame, EditorCommandSource::kMenuOrKeyBinding));

  // Verify that a webpage can write to the clipboard if the page is unfocused
  // but it is focus exempt.
  frame.GetSettings()->SetClipboardFocusExempt(true);
  EXPECT_TRUE(
      ClipboardCommands::CanWriteClipboard(frame, EditorCommandSource::kDom));
}

}  // namespace blink

// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/webui/tracked_element/tracked_element_handler.h"

#include <algorithm>
#include <map>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/common/content_client.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_client_initializer.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_ui.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/frame/viewport_intersection_state.mojom.h"
#include "ui/base/interaction/anchored_dialog_registry.h"
#include "ui/base/interaction/element_events.h"
#include "ui/base/interaction/element_highlighter.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/expect_call_in_scope.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/webui/resources/js/tracked_element/tracked_element.mojom.h"
#include "ui/webui/tracked_element/tracked_element_handler_document_singleton.h"
#include "ui/webui/tracked_element/tracked_element_web_ui.h"

#if !BUILDFLAG(IS_ANDROID)
#include "ui/gfx/native_ui_util.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/widget.h"
#endif

namespace ui {

namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestElementIdentifier1);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestElementIdentifier2);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kUnregisteredElementIdentifier);
constexpr std::string_view kTestSecondaryId1 = "3";
constexpr std::string_view kTestSecondaryId2 = "7";
constexpr gfx::RectF kElementBounds{10, 20, 30, 40};
constexpr gfx::RectF kElementBounds2{15, 25, 35, 45};
DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kTestCustomEvent);

auto MakeId(ElementIdentifier id, std::string_view secondary_id) {
  return tracked_element::mojom::TrackedElementIdentifier::New(
      id.GetName(), std::string(secondary_id));
}

class TestTrackedElementManager
    : public tracked_element::mojom::TrackedElementManager {
 public:
  explicit TestTrackedElementManager(
      mojo::PendingReceiver<tracked_element::mojom::TrackedElementManager>
          pending_receiver) {
    receiver_.Bind(std::move(pending_receiver));
    receiver_.set_disconnect_handler(disconnected_.GetCallback());
  }

  void WaitForDisconnect() { ASSERT_TRUE(disconnected_.Wait()); }

  void OnElementHighlightChanged(
      tracked_element::mojom::TrackedElementIdentifierPtr id,
      bool highlighted) override {
    highlight_events_.emplace_back(id->native_identifier, highlighted);
  }

  void OnElementAnchoredDialogChanged(
      tracked_element::mojom::TrackedElementIdentifierPtr id,
      bool has_anchored_dialog) override {
    anchored_dialog_events_.emplace_back(id->native_identifier,
                                         has_anchored_dialog);
  }

  void ClickElement(tracked_element::mojom::TrackedElementIdentifierPtr id,
                    tracked_element::mojom::InputType input_type,
                    ClickElementCallback callback) override {
    interaction_events_.push_back(
        base::StringPrintf("Click:%s:%d", id->native_identifier.c_str(),
                           static_cast<int>(input_type)));
    std::move(callback).Run(true);
  }

  void FocusElement(tracked_element::mojom::TrackedElementIdentifierPtr id,
                    FocusElementCallback callback) override {
    interaction_events_.push_back("Focus:" + id->native_identifier);
    std::move(callback).Run(true);
  }

  void SelectTab(tracked_element::mojom::TrackedElementIdentifierPtr id,
                 uint32_t index,
                 SelectTabCallback callback) override {
    interaction_events_.push_back(base::StringPrintf(
        "SelectTab:%s:%u", id->native_identifier.c_str(), index));
    std::move(callback).Run(true);
  }

  void SelectDropdownItem(
      tracked_element::mojom::TrackedElementIdentifierPtr id,
      uint32_t index,
      SelectDropdownItemCallback callback) override {
    interaction_events_.push_back(base::StringPrintf(
        "SelectDropdownItem:%s:%u", id->native_identifier.c_str(), index));
    std::move(callback).Run(true);
  }

  void EnterText(tracked_element::mojom::TrackedElementIdentifierPtr id,
                 const std::u16string& text,
                 tracked_element::mojom::TextEntryMode mode,
                 EnterTextCallback callback) override {
    interaction_events_.push_back(base::StringPrintf(
        "EnterText:%s:%s:%d", id->native_identifier.c_str(),
        base::UTF16ToUTF8(text).c_str(), static_cast<int>(mode)));
    std::move(callback).Run(true);
  }

  void Confirm(tracked_element::mojom::TrackedElementIdentifierPtr id,
               ConfirmCallback callback) override {
    interaction_events_.push_back("Confirm:" + id->native_identifier);
    std::move(callback).Run(true);
  }

  std::vector<std::pair<std::string, bool>> TakeHighlightEvents() {
    return std::move(highlight_events_);
  }

  std::vector<std::pair<std::string, bool>> TakeAnchoredDialogEvents() {
    return std::move(anchored_dialog_events_);
  }

  std::vector<std::string> TakeInteractionEvents() {
    return std::move(interaction_events_);
  }

 private:
  base::test::TestFuture<void> disconnected_;
  mojo::Receiver<tracked_element::mojom::TrackedElementManager> receiver_{this};
  std::vector<std::pair<std::string, bool>> highlight_events_;
  std::vector<std::pair<std::string, bool>> anchored_dialog_events_;
  std::vector<std::string> interaction_events_;
};

// Records how focus traversal enters it.
class TestAnchoredDialog : public AnchoredDialogRegistry::FocusTarget {
 public:
  TestAnchoredDialog() = default;
  ~TestAnchoredDialog() override = default;

  void set_can_focus(bool can_focus) { can_focus_ = can_focus; }

  // AnchoredDialogRegistry::FocusTarget:
  bool FocusFromAnchor(bool reverse) override {
    focus_calls_.push_back(reverse);
    return can_focus_;
  }

  std::vector<bool> TakeFocusCalls() { return std::move(focus_calls_); }

 private:
  bool can_focus_ = true;
  std::vector<bool> focus_calls_;
};

}  // namespace

class TrackedElementHandlerTest : public content::RenderViewHostTestHarness {
 public:
  TrackedElementHandlerTest() = default;
  ~TrackedElementHandlerTest() override = default;

  void SetUp() override {
    content::SetBrowserClientForTesting(&test_browser_client_);
    content::RenderViewHostTestHarness::SetUp();

    ResetHandler();
  }

  void TearDown() override {
    tracked_element_handler_remote_.reset();
    handler_.reset();
    content::RenderViewHostTestHarness::TearDown();
  }

 protected:
  void ResetHandler() {
    tracked_element_handler_remote_.reset();
    handler_.reset();

    mojo::PendingRemote<tracked_element::mojom::TrackedElementHandler> remote;
    handler_ = std::make_unique<TrackedElementHandler>(
        web_contents(),
        // When there is a consistent way of assigning contexts, use that.
        ui::ElementContext::CreateFakeContextForTesting(web_contents()),
        std::vector<ui::ElementIdentifier>{kTestElementIdentifier1,
                                           kTestElementIdentifier2});
    handler_->BindInterface(remote.InitWithNewPipeAndPassReceiver());
    tracked_element_handler_remote_.Bind(std::move(remote));
  }

  template <typename Fn>
  void ExpectBadMessage(Fn&& fn, std::string_view expected_substr) {
    ResetHandler();
    mojo::test::BadMessageObserver bad_message_observer;
    std::forward<Fn>(fn)();
    EXPECT_THAT(bad_message_observer.WaitForBadMessage(),
                testing::HasSubstr(expected_substr));
  }

  tracked_element::mojom::TrackedElementHandler* handler_remote() {
    return tracked_element_handler_remote_.get();
  }

  TrackedElementHandler* handler() { return handler_.get(); }

  content::ContentBrowserClient test_browser_client_;
  std::unique_ptr<TrackedElementHandler> handler_;
  mojo::Remote<tracked_element::mojom::TrackedElementHandler>
      tracked_element_handler_remote_;
};

TEST_F(TrackedElementHandlerTest, StartsWithNoElement) {
  EXPECT_FALSE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier1));
  EXPECT_FALSE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier2));
}

TEST_F(TrackedElementHandlerTest, ElementCreatedOnEvent) {
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const element =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          kTestElementIdentifier1);
  EXPECT_TRUE(element);
  EXPECT_TRUE(element->IsA<TrackedElementWebUI>());
  EXPECT_FALSE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier2));

  // Verify that we don't leave elements dangling if the handler is destroyed.
  handler_.reset();
  tracked_element_handler_remote_.FlushForTesting();
  EXPECT_FALSE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier1));
  EXPECT_FALSE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier2));
}

TEST_F(TrackedElementHandlerTest, ElementHiddenOnEvent) {
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();
  EXPECT_TRUE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier1));

  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), false, gfx::RectF());
  tracked_element_handler_remote_.FlushForTesting();
  EXPECT_FALSE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier1));
  EXPECT_FALSE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier2));
}

TEST_F(TrackedElementHandlerTest, ElementActivatedOnEvent) {
  UNCALLED_MOCK_CALLBACK(ui::ElementTracker::Callback, activated);
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const tracker = ui::ElementTracker::GetElementTracker();
  auto* const element =
      tracker->GetElementInAnyContext(kTestElementIdentifier1);
  ASSERT_TRUE(element);
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddElementActivatedCallback(
          element->identifier(), element->context(), activated.Get());
  EXPECT_CALL_IN_SCOPE(activated, Run(element), {
    handler_remote()->TrackedElementActivated(
        MakeId(kTestElementIdentifier1, kTestSecondaryId1));
    tracked_element_handler_remote_.FlushForTesting();
  });
}

TEST_F(TrackedElementHandlerTest, ElementCustomEventOnEvent) {
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kCustomEvent);
  kCustomEvent.GetName();  // Register it.
  const std::string event_name = kCustomEvent.GetName();
  UNCALLED_MOCK_CALLBACK(ui::ElementTracker::Callback, custom_event);
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const tracker = ui::ElementTracker::GetElementTracker();
  auto* const element =
      tracker->GetElementInAnyContext(kTestElementIdentifier1);
  ASSERT_TRUE(element);
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
          kCustomEvent, element->context(), custom_event.Get());
  EXPECT_CALL_IN_SCOPE(custom_event, Run(element), {
    handler_remote()->TrackedElementCustomEvent(
        MakeId(kTestElementIdentifier1, kTestSecondaryId1), event_name);
    tracked_element_handler_remote_.FlushForTesting();
  });
}

TEST_F(TrackedElementHandlerTest,
       ElementActivatedIgnoredWhenHiddenOrNonexistent) {
  UNCALLED_MOCK_CALLBACK(ui::ElementTracker::Callback, activated);
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const tracker = ui::ElementTracker::GetElementTracker();
  auto* const element =
      tracker->GetElementInAnyContext(kTestElementIdentifier1);
  ASSERT_TRUE(element);
  const ui::ElementContext context = element->context();
  auto subscription = tracker->AddElementActivatedCallback(
      kTestElementIdentifier1, context, activated.Get());
  EXPECT_CALL(activated, Run).Times(0);

  // Activation for an unknown secondary ID while a sibling secondary ID is
  // visible should be ignored without falling back to the visible sibling.
  {
    mojo::test::BadMessageObserver bad_message_observer;
    handler_remote()->TrackedElementActivated(
        MakeId(kTestElementIdentifier1, kTestSecondaryId2));
    tracked_element_handler_remote_.FlushForTesting();
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

  // Activation arriving after browser-side WebContents hiding should be
  // ignored without reporting a bad message.
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  {
    mojo::test::BadMessageObserver bad_message_observer;
    handler_remote()->TrackedElementActivated(
        MakeId(kTestElementIdentifier1, kTestSecondaryId1));
    tracked_element_handler_remote_.FlushForTesting();
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }
  handler()->OnVisibilityChanged(content::Visibility::VISIBLE);

  // Activation arriving after the element lost visibility in the renderer
  // (which removes it from the secondary map) should also be ignored.
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), false, gfx::RectF());
  tracked_element_handler_remote_.FlushForTesting();
  {
    mojo::test::BadMessageObserver bad_message_observer;
    handler_remote()->TrackedElementActivated(
        MakeId(kTestElementIdentifier1, kTestSecondaryId1));
    tracked_element_handler_remote_.FlushForTesting();
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

  // Activation for a registered identifier whose element has not yet reported
  // visible = true should also be ignored.
  {
    mojo::test::BadMessageObserver bad_message_observer;
    handler_remote()->TrackedElementActivated(
        MakeId(kTestElementIdentifier2, kTestSecondaryId2));
    tracked_element_handler_remote_.FlushForTesting();
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

  // Re-showing the element over the same Mojo pipe still delivers activations.
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();
  auto* const reshown_element =
      tracker->GetElementInAnyContext(kTestElementIdentifier1);
  ASSERT_TRUE(reshown_element);
  EXPECT_CALL_IN_SCOPE(activated, Run(reshown_element), {
    handler_remote()->TrackedElementActivated(
        MakeId(kTestElementIdentifier1, kTestSecondaryId1));
    tracked_element_handler_remote_.FlushForTesting();
  });
}

TEST_F(TrackedElementHandlerTest,
       ElementActivatedReportsBadMessageForInvalidIdentifier) {
  ExpectBadMessage(
      [&] {
        handler_remote()->TrackedElementActivated(
            tracked_element::mojom::TrackedElementIdentifier::New(
                "", std::string(kTestSecondaryId1)));
      },
      "TrackedElementActivated for invalid element.");

  ExpectBadMessage(
      [&] {
        handler_remote()->TrackedElementActivated(
            MakeId(kTestElementIdentifier1, ""));
      },
      "TrackedElementActivated for invalid element.");

  ExpectBadMessage(
      [&] {
        handler_remote()->TrackedElementActivated(
            MakeId(kUnregisteredElementIdentifier, kTestSecondaryId1));
      },
      "TrackedElementActivated for invalid element.");
}

TEST_F(TrackedElementHandlerTest,
       ElementCustomEventIgnoredWhenHiddenOrNonexistent) {
  const std::string event_name = kTestCustomEvent.GetName();
  UNCALLED_MOCK_CALLBACK(ui::ElementTracker::Callback, custom_event);
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const tracker = ui::ElementTracker::GetElementTracker();
  auto* const element =
      tracker->GetElementInAnyContext(kTestElementIdentifier1);
  ASSERT_TRUE(element);
  const ui::ElementContext context = element->context();
  auto subscription = tracker->AddCustomEventCallback(kTestCustomEvent, context,
                                                      custom_event.Get());
  EXPECT_CALL(custom_event, Run).Times(0);

  // Custom event for an unknown secondary ID while a sibling secondary ID is
  // visible should be ignored without falling back to the visible sibling.
  {
    mojo::test::BadMessageObserver bad_message_observer;
    handler_remote()->TrackedElementCustomEvent(
        MakeId(kTestElementIdentifier1, kTestSecondaryId2), event_name);
    tracked_element_handler_remote_.FlushForTesting();
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

  // Custom event arriving after browser-side WebContents hiding should be
  // ignored without reporting a bad message.
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  {
    mojo::test::BadMessageObserver bad_message_observer;
    handler_remote()->TrackedElementCustomEvent(
        MakeId(kTestElementIdentifier1, kTestSecondaryId1), event_name);
    tracked_element_handler_remote_.FlushForTesting();
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }
  handler()->OnVisibilityChanged(content::Visibility::VISIBLE);

  // Custom event arriving after the element lost visibility in the renderer
  // should also be ignored.
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), false, gfx::RectF());
  tracked_element_handler_remote_.FlushForTesting();
  {
    mojo::test::BadMessageObserver bad_message_observer;
    handler_remote()->TrackedElementCustomEvent(
        MakeId(kTestElementIdentifier1, kTestSecondaryId1), event_name);
    tracked_element_handler_remote_.FlushForTesting();
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

  // Custom event for a registered identifier whose element has not yet reported
  // visible = true should also be ignored.
  {
    mojo::test::BadMessageObserver bad_message_observer;
    handler_remote()->TrackedElementCustomEvent(
        MakeId(kTestElementIdentifier2, kTestSecondaryId2), event_name);
    tracked_element_handler_remote_.FlushForTesting();
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

  // Re-showing the element over the same Mojo pipe still delivers custom
  // events.
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();
  auto* const reshown_element =
      tracker->GetElementInAnyContext(kTestElementIdentifier1);
  ASSERT_TRUE(reshown_element);
  EXPECT_CALL_IN_SCOPE(custom_event, Run(reshown_element), {
    handler_remote()->TrackedElementCustomEvent(
        MakeId(kTestElementIdentifier1, kTestSecondaryId1), event_name);
    tracked_element_handler_remote_.FlushForTesting();
  });
}

TEST_F(TrackedElementHandlerTest,
       ElementCustomEventReportsBadMessageForInvalidInput) {
  const std::string event_name = kTestCustomEvent.GetName();

  ExpectBadMessage(
      [&] {
        handler_remote()->TrackedElementCustomEvent(
            tracked_element::mojom::TrackedElementIdentifier::New(
                "", std::string(kTestSecondaryId1)),
            event_name);
      },
      "for invalid element.");

  ExpectBadMessage(
      [&] {
        handler_remote()->TrackedElementCustomEvent(
            MakeId(kTestElementIdentifier1, ""), event_name);
      },
      "for invalid element.");

  ExpectBadMessage(
      [&] {
        handler_remote()->TrackedElementCustomEvent(
            MakeId(kUnregisteredElementIdentifier, kTestSecondaryId1),
            event_name);
      },
      "for invalid element.");

  // An unregistered/invalid custom event name must still report a bad message
  // even when the target element is currently hidden.
  ExpectBadMessage(
      [&] {
        handler_remote()->TrackedElementCustomEvent(
            MakeId(kTestElementIdentifier1, kTestSecondaryId1),
            "kNonexistentCustomEventName");
      },
      "received invalid event name \"kNonexistentCustomEventName\"");
}

TEST_F(TrackedElementHandlerTest,
       VisibilityAndHighlightReportBadMessageForInvalidIdentifier) {
  ExpectBadMessage(
      [&] {
        handler_remote()->TrackedElementVisibilityChanged(
            tracked_element::mojom::TrackedElementIdentifier::New(
                "", std::string(kTestSecondaryId1)),
            true, kElementBounds);
      },
      "TrackedElementVisibilityChanged(true) for invalid element.");

  ExpectBadMessage(
      [&] {
        handler_remote()->TrackedElementVisibilityChanged(
            MakeId(kTestElementIdentifier1, ""), true, kElementBounds);
      },
      "TrackedElementVisibilityChanged(true) for invalid element.");

  ExpectBadMessage(
      [&] {
        handler_remote()->TrackedElementVisibilityChanged(
            MakeId(kUnregisteredElementIdentifier, kTestSecondaryId1), true,
            kElementBounds);
      },
      "TrackedElementVisibilityChanged(true) for invalid element.");

  ExpectBadMessage(
      [&] {
        handler_remote()->TrackedElementCanHighlightChanged(
            tracked_element::mojom::TrackedElementIdentifier::New(
                "", std::string(kTestSecondaryId1)),
            true);
      },
      "TrackedElementCanHighlightChanged for invalid element.");

  ExpectBadMessage(
      [&] {
        handler_remote()->TrackedElementCanHighlightChanged(
            MakeId(kTestElementIdentifier1, ""), true);
      },
      "TrackedElementCanHighlightChanged for invalid element.");

  ExpectBadMessage(
      [&] {
        handler_remote()->TrackedElementCanHighlightChanged(
            MakeId(kUnregisteredElementIdentifier, kTestSecondaryId1), true);
      },
      "TrackedElementCanHighlightChanged for invalid element.");
}

TEST_F(TrackedElementHandlerTest,
       UnregisteredIdentifierWithoutWebContentsDoesNotCrash) {
  mojo::Remote<tracked_element::mojom::TrackedElementHandler> remote;
  TrackedElementHandler headless_handler(
      /*web_contents=*/nullptr, remote.BindNewPipeAndPassReceiver(),
      ui::ElementContext::CreateFakeContextForTesting(1),
      std::vector<ui::ElementIdentifier>{kTestElementIdentifier1});

  mojo::test::BadMessageObserver bad_message_observer;
  remote->TrackedElementActivated(
      MakeId(kUnregisteredElementIdentifier, kTestSecondaryId1));
  EXPECT_THAT(
      bad_message_observer.WaitForBadMessage(),
      testing::HasSubstr("TrackedElementActivated for invalid element."));
}

TEST_F(TrackedElementHandlerTest,
       ElementBoundsChangedEventFiredOnBoundsChange) {
  UNCALLED_MOCK_CALLBACK(ui::ElementTracker::Callback, bounds_changed);
  // Make element visible with initial bounds.
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const tracker = ui::ElementTracker::GetElementTracker();
  auto* const element =
      tracker->GetElementInAnyContext(kTestElementIdentifier1);
  ASSERT_TRUE(element);

  // Subscribe to bounds changed event.
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
          kElementBoundsChangedEvent, element->context(), bounds_changed.Get());

  // Change bounds - should trigger the event.
  EXPECT_CALL_IN_SCOPE(bounds_changed, Run(element), {
    handler_remote()->TrackedElementVisibilityChanged(
        MakeId(kTestElementIdentifier1, kTestSecondaryId1), true,
        kElementBounds2);
    tracked_element_handler_remote_.FlushForTesting();
  });
}

TEST_F(TrackedElementHandlerTest,
       ElementBoundsChangedEventNotFiredWhenBoundsUnchanged) {
  UNCALLED_MOCK_CALLBACK(ui::ElementTracker::Callback, bounds_changed);

  // Make element visible with initial bounds.
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const tracker = ui::ElementTracker::GetElementTracker();
  auto* const element =
      tracker->GetElementInAnyContext(kTestElementIdentifier1);
  ASSERT_TRUE(element);

  // Subscribe to bounds changed event.
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
          kElementBoundsChangedEvent, element->context(), bounds_changed.Get());

  // Send same bounds - should NOT trigger the event.
  EXPECT_CALL(bounds_changed, Run).Times(0);
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();
}

TEST_F(TrackedElementHandlerTest, ElementBoundsChangedEventNotFiredWhenHidden) {
  UNCALLED_MOCK_CALLBACK(ui::ElementTracker::Callback, bounds_changed);

  // Make element visible with initial bounds.
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const tracker = ui::ElementTracker::GetElementTracker();
  auto* const element =
      tracker->GetElementInAnyContext(kTestElementIdentifier1);
  ASSERT_TRUE(element);

  // Subscribe to bounds changed event.
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
          kElementBoundsChangedEvent, element->context(), bounds_changed.Get());

  // Hide element - should NOT trigger bounds changed event.
  EXPECT_CALL(bounds_changed, Run).Times(0);
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), false, gfx::RectF());
  tracked_element_handler_remote_.FlushForTesting();
}

TEST_F(TrackedElementHandlerTest, MultipleIdentifiers) {
  // Show two elements.
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier2, kTestSecondaryId2), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();
  EXPECT_TRUE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier1));
  EXPECT_TRUE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier2));

  // Hide one element.
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), false, gfx::RectF());
  tracked_element_handler_remote_.FlushForTesting();
  EXPECT_FALSE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier1));
  EXPECT_TRUE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier2));

  // Hide the other element.
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier2, kTestSecondaryId2), false, gfx::RectF());
  tracked_element_handler_remote_.FlushForTesting();
  EXPECT_FALSE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier1));
  EXPECT_FALSE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier2));

  // Re-show an element.
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();
  EXPECT_TRUE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier1));
  EXPECT_FALSE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier2));
}

TEST_F(TrackedElementHandlerTest, DestroyHandlerCleansUpElement) {
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const element =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          kTestElementIdentifier1);
  ASSERT_TRUE(element);
  EXPECT_EQ(kTestSecondaryId1, element->GetSecondaryIdentifier());
  const ui::ElementContext context = element->context();
  EXPECT_TRUE(ui::ElementTracker::GetElementTracker()->IsElementVisible(
      kTestElementIdentifier1, context));
  handler_.reset();
  tracked_element_handler_remote_.FlushForTesting();
  EXPECT_FALSE(ui::ElementTracker::GetElementTracker()->IsElementVisible(
      kTestElementIdentifier1, context));
}

TEST_F(TrackedElementHandlerTest, CanHighlight) {
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier2, kTestSecondaryId2), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();
  auto* const element1 =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          kTestElementIdentifier1);
  ASSERT_TRUE(element1);
  auto* const element2 =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          kTestElementIdentifier2);
  ASSERT_TRUE(element2);
  EXPECT_FALSE(
      ui::ElementHighlighter::GetElementHighlighter()->CanBeHighlighted(
          element1));
  EXPECT_FALSE(
      ui::ElementHighlighter::GetElementHighlighter()->CanBeHighlighted(
          element2));

  handler_remote()->TrackedElementCanHighlightChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true);
  handler_remote()->TrackedElementCanHighlightChanged(
      MakeId(kTestElementIdentifier2, kTestSecondaryId2), false);
  tracked_element_handler_remote_.FlushForTesting();

  EXPECT_TRUE(ui::ElementHighlighter::GetElementHighlighter()->CanBeHighlighted(
      element1));
  EXPECT_FALSE(
      ui::ElementHighlighter::GetElementHighlighter()->CanBeHighlighted(
          element2));
}

TEST_F(TrackedElementHandlerTest, Highlight) {
  mojo::Remote<tracked_element::mojom::TrackedElementManager> manager_remote;

  TestTrackedElementManager manager(
      manager_remote.BindNewPipeAndPassReceiver());

  handler_remote()->SetManager(manager_remote.Unbind());
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier2, kTestSecondaryId2), true, kElementBounds);
  handler_remote()->TrackedElementCanHighlightChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true);
  handler_remote()->TrackedElementCanHighlightChanged(
      MakeId(kTestElementIdentifier2, kTestSecondaryId2), false);
  tracked_element_handler_remote_.FlushForTesting();

  auto* element1 =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          kTestElementIdentifier1);
  ASSERT_TRUE(element1);
  auto* element2 =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          kTestElementIdentifier2);
  ASSERT_TRUE(element2);

  // Add 2 highlights, release 1, should just have one highlight event.
  auto hl1 =
      ui::ElementHighlighter::GetElementHighlighter()->AddHighlight(element1);
  ASSERT_TRUE(hl1);
  auto hl2 =
      ui::ElementHighlighter::GetElementHighlighter()->AddHighlight(element1);
  ASSERT_TRUE(hl2);
  hl1.reset();
  handler_->FlushManagerRemoteForTesting();
  EXPECT_THAT(
      manager.TakeHighlightEvents(),
      testing::ElementsAre(std::pair(kTestElementIdentifier1.GetName(), true)));

  // Release the remaining highlight on element 1, and try to acquire one
  // on element 2. The latter should return null since it's not highlightable.
  hl2.reset();
  auto hl3 =
      ui::ElementHighlighter::GetElementHighlighter()->AddHighlight(element2);
  EXPECT_FALSE(hl3);
  handler_->FlushManagerRemoteForTesting();
  EXPECT_THAT(manager.TakeHighlightEvents(),
              testing::ElementsAre(
                  std::pair(kTestElementIdentifier1.GetName(), false)));

  // Now enable highlighting for element2 as well.
  handler_remote()->TrackedElementCanHighlightChanged(
      MakeId(kTestElementIdentifier2, kTestSecondaryId2), true);
  tracked_element_handler_remote_.FlushForTesting();

  // Grab and release HL on it.
  auto hl4 =
      ui::ElementHighlighter::GetElementHighlighter()->AddHighlight(element2);
  ASSERT_TRUE(hl4);
  hl4.reset();
  handler_->FlushManagerRemoteForTesting();
  EXPECT_THAT(manager.TakeHighlightEvents(),
              testing::ElementsAre(
                  std::pair(kTestElementIdentifier2.GetName(), true),
                  std::pair(kTestElementIdentifier2.GetName(), false)));
}

TEST_F(TrackedElementHandlerTest, AnchoredDialogState) {
  mojo::Remote<tracked_element::mojom::TrackedElementManager> manager_remote;
  TestTrackedElementManager manager(
      manager_remote.BindNewPipeAndPassReceiver());
  handler_remote()->SetManager(manager_remote.Unbind());
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const element =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          kTestElementIdentifier1);
  ASSERT_TRUE(element);

  // The WebUI is told when the first dialog is anchored and when the last one
  // goes away.
  TestAnchoredDialog dialog1;
  TestAnchoredDialog dialog2;
  auto registration1 =
      AnchoredDialogRegistry::GetInstance()->Register(element, dialog1);
  ASSERT_TRUE(registration1);
  auto registration2 =
      AnchoredDialogRegistry::GetInstance()->Register(element, dialog2);
  ASSERT_TRUE(registration2);
  handler_->FlushManagerRemoteForTesting();
  EXPECT_THAT(
      manager.TakeAnchoredDialogEvents(),
      testing::ElementsAre(std::pair(kTestElementIdentifier1.GetName(), true)));

  registration1.reset();
  handler_->FlushManagerRemoteForTesting();
  EXPECT_THAT(manager.TakeAnchoredDialogEvents(), testing::IsEmpty());

  registration2.reset();
  handler_->FlushManagerRemoteForTesting();
  EXPECT_THAT(manager.TakeAnchoredDialogEvents(),
              testing::ElementsAre(
                  std::pair(kTestElementIdentifier1.GetName(), false)));
}

TEST_F(TrackedElementHandlerTest, FocusAnchoredDialog) {
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();
  auto* const element =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          kTestElementIdentifier1);
  ASSERT_TRUE(element);

  auto focus_anchored_dialog = [&](bool reverse) {
    base::test::TestFuture<bool> success;
    handler_remote()->FocusAnchoredDialog(
        MakeId(kTestElementIdentifier1, kTestSecondaryId1), reverse,
        success.GetCallback());
    return success.Get();
  };

  // Nothing to focus yet.
  EXPECT_FALSE(focus_anchored_dialog(/*reverse=*/false));

  // The most recently anchored dialog is entered.
  TestAnchoredDialog dialog1;
  TestAnchoredDialog dialog2;
  auto registration1 =
      AnchoredDialogRegistry::GetInstance()->Register(element, dialog1);
  auto registration2 =
      AnchoredDialogRegistry::GetInstance()->Register(element, dialog2);
  EXPECT_TRUE(focus_anchored_dialog(/*reverse=*/false));
  EXPECT_THAT(dialog1.TakeFocusCalls(), testing::IsEmpty());
  EXPECT_THAT(dialog2.TakeFocusCalls(), testing::ElementsAre(false));

  registration2.reset();
  EXPECT_TRUE(focus_anchored_dialog(/*reverse=*/true));
  EXPECT_THAT(dialog1.TakeFocusCalls(), testing::ElementsAre(true));

  // Failure to move focus is reported.
  dialog1.set_can_focus(false);
  EXPECT_FALSE(focus_anchored_dialog(/*reverse=*/false));
  EXPECT_THAT(dialog1.TakeFocusCalls(), testing::ElementsAre(false));
  dialog1.set_can_focus(true);

  // Focus isn't moved while the WebUI doesn't have keyboard focus.
  handler_->SetHasKeyboardFocusForTesting(false);
  EXPECT_FALSE(focus_anchored_dialog(/*reverse=*/false));
  EXPECT_THAT(dialog1.TakeFocusCalls(), testing::IsEmpty());
  handler_->SetHasKeyboardFocusForTesting(std::nullopt);

  // An element that doesn't exist (any more) has no dialog to focus.
  base::test::TestFuture<bool> unknown_element;
  handler_remote()->FocusAnchoredDialog(
      MakeId(kTestElementIdentifier1, kTestSecondaryId2), /*reverse=*/false,
      unknown_element.GetCallback());
  EXPECT_FALSE(unknown_element.Get());
  EXPECT_THAT(dialog1.TakeFocusCalls(), testing::IsEmpty());

  registration1.reset();
  EXPECT_FALSE(focus_anchored_dialog(/*reverse=*/false));
}

TEST_F(TrackedElementHandlerTest, AnchoredDialogOutlivesElement) {
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();
  auto* const element =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          kTestElementIdentifier1);
  ASSERT_TRUE(element);

  TestAnchoredDialog dialog;
  auto registration =
      AnchoredDialogRegistry::GetInstance()->Register(element, dialog);
  ASSERT_TRUE(registration);

  // Hiding the element destroys it, which takes the dialog out of its focus
  // order.
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), false, gfx::RectF());
  tracked_element_handler_remote_.FlushForTesting();
  ASSERT_FALSE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
      kTestElementIdentifier1));

  base::test::TestFuture<bool> success;
  handler_remote()->FocusAnchoredDialog(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), /*reverse=*/false,
      success.GetCallback());
  EXPECT_FALSE(success.Get());
  EXPECT_THAT(dialog.TakeFocusCalls(), testing::IsEmpty());

  // Releasing the registration afterwards is safe.
  registration.reset();
}

TEST_F(TrackedElementHandlerTest, Interaction) {
  mojo::Remote<tracked_element::mojom::TrackedElementManager> manager_remote;
  TestTrackedElementManager manager(
      manager_remote.BindNewPipeAndPassReceiver());

  handler_remote()->SetManager(manager_remote.Unbind());
  tracked_element_handler_remote_.FlushForTesting();

  TrackedElementWebUI element(handler(), kTestElementIdentifier1, "1",
                              handler()->context());

  const std::string name = kTestElementIdentifier1.GetName();
  EXPECT_TRUE(handler()->ClickElement(element));
  EXPECT_THAT(
      manager.TakeInteractionEvents(),
      testing::ElementsAre(base::StringPrintf(
          "Click:%s:%d", name.c_str(),
          static_cast<int>(tracked_element::mojom::InputType::kDontCare))));

  EXPECT_TRUE(handler()->ClickElement(
      element, tracked_element::mojom::InputType::kKeyboard));
  EXPECT_THAT(
      manager.TakeInteractionEvents(),
      testing::ElementsAre(base::StringPrintf(
          "Click:%s:%d", name.c_str(),
          static_cast<int>(tracked_element::mojom::InputType::kKeyboard))));

  EXPECT_TRUE(handler()->FocusElement(element));
  EXPECT_THAT(manager.TakeInteractionEvents(),
              testing::ElementsAre("Focus:" + name));

  EXPECT_TRUE(handler()->SelectTab(element, 2));
  EXPECT_THAT(manager.TakeInteractionEvents(),
              testing::ElementsAre("SelectTab:" + name + ":2"));

  EXPECT_TRUE(handler()->SelectDropdownItem(element, 1));
  EXPECT_THAT(manager.TakeInteractionEvents(),
              testing::ElementsAre("SelectDropdownItem:" + name + ":1"));

  EXPECT_TRUE(handler()->EnterText(
      element, u"hello", tracked_element::mojom::TextEntryMode::kAppend));
  EXPECT_THAT(manager.TakeInteractionEvents(),
              testing::ElementsAre("EnterText:" + name + ":hello:2"));

  EXPECT_TRUE(handler()->EnterText(
      element, u"hello", tracked_element::mojom::TextEntryMode::kReplaceAll));
  EXPECT_THAT(manager.TakeInteractionEvents(),
              testing::ElementsAre("EnterText:" + name + ":hello:0"));

  EXPECT_TRUE(handler()->Confirm(element));
  EXPECT_THAT(manager.TakeInteractionEvents(),
              testing::ElementsAre("Confirm:" + name));
}

TEST_F(TrackedElementHandlerTest,
       WebContentsVisibilityChangesElementVisibility) {
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const tracker = ui::ElementTracker::GetElementTracker();
  auto* const element =
      tracker->GetElementInAnyContext(kTestElementIdentifier1);
  ASSERT_TRUE(element);
  const ui::ElementContext context = element->context();
  EXPECT_TRUE(tracker->IsElementVisible(kTestElementIdentifier1, context));

  // Hide WebContents.
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_FALSE(tracker->IsElementVisible(kTestElementIdentifier1, context));

  // Show WebContents.
  handler()->OnVisibilityChanged(content::Visibility::VISIBLE);
  EXPECT_TRUE(tracker->IsElementVisible(kTestElementIdentifier1, context));
}

TEST_F(TrackedElementHandlerTest, SubframeOcclusionChangesElementVisibility) {
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();

  content::RenderFrameHost* const subframe_rfh =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  ASSERT_TRUE(subframe_rfh);

  mojo::Remote<tracked_element::mojom::TrackedElementHandler> remote;
  const ui::ElementContext context =
      ui::ElementContext::CreateFakeContextForTesting(web_contents());
  auto test_handler = std::make_unique<TrackedElementHandler>(
      web_contents(), remote.BindNewPipeAndPassReceiver(), context,
      std::vector<ui::ElementIdentifier>{kTestElementIdentifier1},
      subframe_rfh);

  remote->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  remote.FlushForTesting();

  auto* const tracker = ui::ElementTracker::GetElementTracker();
  EXPECT_TRUE(tracker->IsElementVisible(kTestElementIdentifier1, context));

  // Mark subframe as possibly occluded by a parent-frame overlay.
  blink::mojom::ViewportIntersectionState occluded_state;
  occluded_state.viewport_intersection = gfx::Rect(0, 0, 100, 100);
  occluded_state.occlusion_state =
      blink::mojom::FrameOcclusionState::kPossiblyOccluded;
  test_handler->OnRemoteSubframeViewportIntersectionStateChanged(
      subframe_rfh, occluded_state);
  EXPECT_FALSE(tracker->IsElementVisible(kTestElementIdentifier1, context));

  // Unocclude subframe.
  blink::mojom::ViewportIntersectionState unoccluded_state;
  unoccluded_state.viewport_intersection = gfx::Rect(0, 0, 100, 100);
  unoccluded_state.occlusion_state =
      blink::mojom::FrameOcclusionState::kGuaranteedNotOccluded;
  test_handler->OnRemoteSubframeViewportIntersectionStateChanged(
      subframe_rfh, unoccluded_state);
  EXPECT_TRUE(tracker->IsElementVisible(kTestElementIdentifier1, context));

  // Mark subframe as hidden for media playback.
  blink::mojom::ViewportIntersectionState hidden_state;
  hidden_state.viewport_intersection = gfx::Rect(0, 0, 100, 100);
  hidden_state.occlusion_state =
      blink::mojom::FrameOcclusionState::kGuaranteedNotOccluded;
  hidden_state.is_hidden_for_media_playback = true;
  test_handler->OnRemoteSubframeViewportIntersectionStateChanged(subframe_rfh,
                                                                 hidden_state);
  EXPECT_FALSE(tracker->IsElementVisible(kTestElementIdentifier1, context));

  // Deleted subframe should clear occlusion.
  test_handler->RenderFrameDeleted(subframe_rfh);
  EXPECT_TRUE(tracker->IsElementVisible(kTestElementIdentifier1, context));
}

TEST_F(TrackedElementHandlerTest, DestroyHandlerHidesElement) {
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const tracker = ui::ElementTracker::GetElementTracker();
  auto* const element =
      tracker->GetElementInAnyContext(kTestElementIdentifier1);
  ASSERT_TRUE(element);
  const ui::ElementContext context = element->context();
  EXPECT_TRUE(tracker->IsElementVisible(kTestElementIdentifier1, context));

  // Destroy handler (simulates WebContents being destroyed).
  handler_.reset();
  EXPECT_FALSE(tracker->IsElementVisible(kTestElementIdentifier1, context));
}

// Verifies that a WebContents visibility change triggered synchronously from an
// ElementHidden callback during ~TrackedElementHandler() does not re-enter
// UpdateAllEffectiveVisibilities() while `elements_` is being destroyed.
TEST_F(TrackedElementHandlerTest,
       DestroyHandlerIgnoresReentrantWebContentsVisibilityChange) {
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier2, kTestSecondaryId2), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const tracker = ui::ElementTracker::GetElementTracker();
  const ui::ElementContext context = handler()->context();
  ASSERT_TRUE(tracker->IsElementVisible(kTestElementIdentifier1, context));
  ASSERT_TRUE(tracker->IsElementVisible(kTestElementIdentifier2, context));

  bool hidden_called = false;
  auto subscription = tracker->AddElementHiddenCallback(
      kTestElementIdentifier1, context,
      base::BindLambdaForTesting([&](ui::TrackedElement* el) {
        hidden_called = true;
        // Mirrors closing an anchored Aura widget synchronously and triggering
        // occlusion recomputation on the still-alive WebContents.
        web_contents()->WasHidden();
        EXPECT_TRUE(el->AsA<TrackedElementWebUI>()
                        ->handler()
                        ->is_web_contents_visible());
      }));

  handler_.reset();
  EXPECT_TRUE(hidden_called);
  EXPECT_FALSE(tracker->IsElementVisible(kTestElementIdentifier1, context));
  EXPECT_FALSE(tracker->IsElementVisible(kTestElementIdentifier2, context));
}

// Verifies that releasing a highlight handle and anchored-dialog registration
// from an ElementHidden callback during ~TrackedElementHandler() still finds
// `manager_remote_` alive rather than accessing a destroyed member.
TEST_F(TrackedElementHandlerTest,
       DestroyHandlerReleasesHighlightAndAnchoredDialogSafely) {
  mojo::Remote<tracked_element::mojom::TrackedElementManager> manager_remote;
  TestTrackedElementManager manager(
      manager_remote.BindNewPipeAndPassReceiver());
  handler_remote()->SetManager(manager_remote.Unbind());
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  handler_remote()->TrackedElementCanHighlightChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const tracker = ui::ElementTracker::GetElementTracker();
  auto* const element =
      tracker->GetElementInAnyContext(kTestElementIdentifier1);
  ASSERT_TRUE(element);

  auto highlight =
      ui::ElementHighlighter::GetElementHighlighter()->AddHighlight(element);
  ASSERT_TRUE(highlight);
  TestAnchoredDialog dialog;
  auto registration =
      AnchoredDialogRegistry::GetInstance()->Register(element, dialog);
  ASSERT_TRUE(registration);

  auto subscription = tracker->AddElementHiddenCallback(
      kTestElementIdentifier1, element->context(),
      base::BindLambdaForTesting([&](ui::TrackedElement*) {
        highlight.reset();
        registration.reset();
      }));

  handler_.reset();
  manager.WaitForDisconnect();
  EXPECT_THAT(manager.TakeHighlightEvents(),
              testing::ElementsAre(
                  std::pair(kTestElementIdentifier1.GetName(), true),
                  std::pair(kTestElementIdentifier1.GetName(), false)));
  EXPECT_THAT(manager.TakeAnchoredDialogEvents(),
              testing::ElementsAre(
                  std::pair(kTestElementIdentifier1.GetName(), true),
                  std::pair(kTestElementIdentifier1.GetName(), false)));
}

TEST_F(TrackedElementHandlerTest, VisibilityLockPreventsHiding) {
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const tracker = ui::ElementTracker::GetElementTracker();
  auto* const element =
      tracker->GetElementInAnyContext(kTestElementIdentifier1);
  ASSERT_TRUE(element);
  const ui::ElementContext context = element->context();
  EXPECT_TRUE(tracker->IsElementVisible(kTestElementIdentifier1, context));

  // Acquire lock.
  auto lock = element->AsA<TrackedElementWebUI>()->LockVisible();
  ASSERT_TRUE(lock);

  // Hide WebContents.
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  // Element should still be visible because of the lock.
  EXPECT_TRUE(tracker->IsElementVisible(kTestElementIdentifier1, context));

  // Release lock.
  lock.reset();
  // Now it should be hidden.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !tracker->IsElementVisible(kTestElementIdentifier1, context);
  }));
}

TEST_F(TrackedElementHandlerTest, MultipleVisibilityLocks) {
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const tracker = ui::ElementTracker::GetElementTracker();
  auto* const element =
      tracker->GetElementInAnyContext(kTestElementIdentifier1);
  ASSERT_TRUE(element);
  const ui::ElementContext context = element->context();

  auto lock1 = element->AsA<TrackedElementWebUI>()->LockVisible();
  auto lock2 = element->AsA<TrackedElementWebUI>()->LockVisible();

  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_TRUE(tracker->IsElementVisible(kTestElementIdentifier1, context));

  lock1.reset();
  EXPECT_TRUE(tracker->IsElementVisible(kTestElementIdentifier1, context));

  lock2.reset();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !tracker->IsElementVisible(kTestElementIdentifier1, context);
  }));
}

// Tests for multiple elements with the same ElementIdentifier but different
// secondary identifiers.
class TrackedElementHandlerSecondaryIdentifierTest
    : public TrackedElementHandlerTest {
 public:
  TrackedElementHandlerSecondaryIdentifierTest() = default;
  ~TrackedElementHandlerSecondaryIdentifierTest() override = default;

  using ElementMap = std::map<std::string, ui::TrackedElement*>;

  void ShowElements() {
    handler_remote()->TrackedElementVisibilityChanged(
        MakeId(kTestElementIdentifier1, kTestSecondaryId1), true,
        kElementBounds);
    handler_remote()->TrackedElementVisibilityChanged(
        MakeId(kTestElementIdentifier1, kTestSecondaryId2), true,
        kElementBounds2);
    tracked_element_handler_remote_.FlushForTesting();
  }

  ElementMap GetElements() {
    auto* const tracker = ui::ElementTracker::GetElementTracker();
    auto elements =
        tracker->GetAllMatchingElementsInAnyContext(kTestElementIdentifier1);
    ElementMap result;
    for (TrackedElement* el : elements) {
      CHECK(el->IsA<TrackedElementWebUI>());
      CHECK(result.emplace(el->GetSecondaryIdentifier(), el).second);
    }
    return result;
  }
};

TEST_F(TrackedElementHandlerSecondaryIdentifierTest, VerifyAllElementsCreated) {
  ShowElements();
  auto elements = GetElements();
  EXPECT_EQ(2U, elements.size());
  EXPECT_TRUE(elements.contains(std::string(kTestSecondaryId1)));
  EXPECT_TRUE(elements.contains(std::string(kTestSecondaryId2)));
}

TEST_F(TrackedElementHandlerSecondaryIdentifierTest, HideOneElement) {
  ShowElements();
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), false,
      kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto elements = GetElements();
  EXPECT_EQ(1U, elements.size());
  EXPECT_TRUE(elements.contains(std::string(kTestSecondaryId2)));
}

TEST_F(TrackedElementHandlerSecondaryIdentifierTest, TrackedElementActivated) {
  UNCALLED_MOCK_CALLBACK(ElementTracker::Callback, activated_callback);
  const auto subscription =
      ElementTracker::GetElementTracker()->AddElementActivatedCallback(
          kTestElementIdentifier1, handler()->context(),
          activated_callback.Get());

  ShowElements();
  auto elements = GetElements();

  EXPECT_CALL_IN_SCOPE(
      activated_callback, Run(elements[std::string(kTestSecondaryId1)]), {
        handler_remote()->TrackedElementActivated(
            MakeId(kTestElementIdentifier1, kTestSecondaryId1));
        tracked_element_handler_remote_.FlushForTesting();
      });

  EXPECT_CALL_IN_SCOPE(
      activated_callback, Run(elements[std::string(kTestSecondaryId2)]), {
        handler_remote()->TrackedElementActivated(
            MakeId(kTestElementIdentifier1, kTestSecondaryId2));
        tracked_element_handler_remote_.FlushForTesting();
      });
}

TEST_F(TrackedElementHandlerSecondaryIdentifierTest,
       TrackedElementCustomEvent) {
  UNCALLED_MOCK_CALLBACK(ElementTracker::Callback, event_callback);
  const auto subscription =
      ElementTracker::GetElementTracker()->AddCustomEventCallback(
          kTestCustomEvent, handler()->context(), event_callback.Get());

  ShowElements();
  auto elements = GetElements();

  EXPECT_CALL_IN_SCOPE(event_callback,
                       Run(elements[std::string(kTestSecondaryId1)]), {
                         handler_remote()->TrackedElementCustomEvent(
                             MakeId(kTestElementIdentifier1, kTestSecondaryId1),
                             kTestCustomEvent.GetName());
                         tracked_element_handler_remote_.FlushForTesting();
                       });

  EXPECT_CALL_IN_SCOPE(event_callback,
                       Run(elements[std::string(kTestSecondaryId2)]), {
                         handler_remote()->TrackedElementCustomEvent(
                             MakeId(kTestElementIdentifier1, kTestSecondaryId2),
                             kTestCustomEvent.GetName());
                         tracked_element_handler_remote_.FlushForTesting();
                       });
}

#if !BUILDFLAG(IS_ANDROID)
class TrackedElementHandlerWidgetTest : public views::test::WidgetTest {
 public:
  TrackedElementHandlerWidgetTest()
      : views::test::WidgetTest(std::unique_ptr<base::test::TaskEnvironment>(
            std::make_unique<content::BrowserTaskEnvironment>())) {}
  ~TrackedElementHandlerWidgetTest() override = default;

  void SetUp() override {
    content::SetBrowserClientForTesting(&test_browser_client_);
    rvh_enabler_ = std::make_unique<content::RenderViewHostTestEnabler>();
    views::test::WidgetTest::SetUp();

    browser_context_ = std::make_unique<content::TestBrowserContext>();
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        browser_context_.get(), nullptr);

    mojo::PendingRemote<tracked_element::mojom::TrackedElementHandler> remote;
    handler_ = std::make_unique<TrackedElementHandler>(
        web_contents_.get(),
        // When there is a consistent way of assigning contexts, use that.
        ui::ElementContext::CreateFakeContextForTesting(web_contents_.get()),
        std::vector<ui::ElementIdentifier>{kTestElementIdentifier1,
                                           kTestElementIdentifier2});
    handler_->BindInterface(remote.InitWithNewPipeAndPassReceiver());
    tracked_element_handler_remote_.Bind(std::move(remote));
  }

  void TearDown() override {
    tracked_element_handler_remote_.reset();
    handler_.reset();
    web_contents_.reset();
    browser_context_.reset();
    rvh_enabler_.reset();
    views::test::WidgetTest::TearDown();
  }

 protected:
  tracked_element::mojom::TrackedElementHandler* handler_remote() {
    return tracked_element_handler_remote_.get();
  }

  TrackedElementHandler* handler() { return handler_.get(); }

  content::ContentBrowserClient test_browser_client_;
  std::unique_ptr<content::RenderViewHostTestEnabler> rvh_enabler_;
  std::unique_ptr<content::BrowserContext> browser_context_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<content::TestWebUI> test_web_ui_;
  std::unique_ptr<TrackedElementHandler> handler_;
  mojo::Remote<tracked_element::mojom::TrackedElementHandler>
      tracked_element_handler_remote_;
};

TEST_F(TrackedElementHandlerWidgetTest, GetNativeView) {
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const element =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          kTestElementIdentifier1);
  ASSERT_TRUE(element);
  EXPECT_TRUE(element->IsA<TrackedElementWebUI>());

  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params =
      CreateParams(views::Widget::InitParams::TYPE_WINDOW);
  params.ownership = views::Widget::InitParams::CLIENT_OWNS_WIDGET;
  widget->Init(std::move(params));
  widget->Show();

  auto* webview = widget->SetClientContentsView(
      std::make_unique<views::WebView>(browser_context_.get()));
  webview->SetWebContents(web_contents_.get());

  // The element should return the native view of the widget.
  EXPECT_EQ(widget->GetNativeView(), element->GetNativeView());

  webview->SetWebContents(nullptr);
  widget->CloseNow();
}

TEST_F(TrackedElementHandlerWidgetTest, GetWebView) {
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const element =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          kTestElementIdentifier1);
  ASSERT_TRUE(element);
  auto* const webui_element = element->AsA<TrackedElementWebUI>();
  ASSERT_TRUE(webui_element);

  // Before widget is initialized, GetWebView() should return nullptr.
  EXPECT_EQ(nullptr, handler_->GetWebView());
  EXPECT_EQ(nullptr, webui_element->GetWebView());

  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params =
      CreateParams(views::Widget::InitParams::TYPE_WINDOW);
  params.ownership = views::Widget::InitParams::CLIENT_OWNS_WIDGET;
  widget->Init(std::move(params));
  widget->Show();

  auto* webview = widget->SetClientContentsView(
      std::make_unique<views::WebView>(browser_context_.get()));
  webview->SetWebContents(web_contents_.get());

  // Should discover the WebView automatically.
  EXPECT_EQ(webview, handler_->GetWebView());
  EXPECT_EQ(webview, webui_element->GetWebView());

  // Explicitly setting WebView should also work.
  auto custom_webview =
      std::make_unique<views::WebView>(browser_context_.get());
  custom_webview->SetWebContents(web_contents_.get());
  handler_->SetWebViewForTesting(custom_webview.get());
  EXPECT_EQ(custom_webview.get(), handler_->GetWebView());
  handler_->SetWebViewForTesting(webview);
  EXPECT_EQ(webview, handler_->GetWebView());

  custom_webview->SetWebContents(nullptr);
  webview->SetWebContents(nullptr);
  widget->CloseNow();
}
#endif

TEST_F(TrackedElementHandlerTest, GetBoundsInWebContents) {
  handler_remote()->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  tracked_element_handler_remote_.FlushForTesting();

  auto* const element =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          kTestElementIdentifier1);
  ASSERT_TRUE(element);
  auto* const webui_element = element->AsA<TrackedElementWebUI>();
  ASSERT_TRUE(webui_element);
  EXPECT_EQ(gfx::ToRoundedRect(kElementBounds),
            webui_element->GetBoundsInWebContents());
}

class TestWebUIController : public content::WebUIController {
 public:
  explicit TestWebUIController(content::WebUI* web_ui)
      : content::WebUIController(web_ui) {}
  ~TestWebUIController() override = default;
};

TEST_F(TrackedElementHandlerTest, DocumentSingleton) {
  content::TestWebUI test_web_ui;
  test_web_ui.set_web_contents(web_contents());
  auto controller = std::make_unique<TestWebUIController>(&test_web_ui);

  // Initially should return null.
  EXPECT_FALSE(TrackedElementHandlerDocumentSingleton::GetOrCreate(main_rfh()));

  // Register.
  TrackedElementHandlerDocumentSingleton::Register(controller.get(),
                                                   {kTestElementIdentifier1});

  // Now should return a valid handler.
  auto handler =
      TrackedElementHandlerDocumentSingleton::GetOrCreate(main_rfh());
  ASSERT_TRUE(handler);
  EXPECT_EQ(web_contents(), handler->web_contents());

  // Retrieving again should return the same handler.
  EXPECT_EQ(
      handler.get(),
      TrackedElementHandlerDocumentSingleton::GetOrCreate(main_rfh()).get());
}

TEST_F(TrackedElementHandlerTest, DocumentSingletonAsync) {
  content::TestWebUI test_web_ui;
  test_web_ui.set_web_contents(web_contents());
  auto controller = std::make_unique<TestWebUIController>(&test_web_ui);

  base::test::TestFuture<base::WeakPtr<TrackedElementHandler>> future;

  // Initially should not invoke callback
  TrackedElementHandlerDocumentSingleton::GetOrCreateAsync(
      main_rfh(), future.GetCallback());
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(future.IsReady());

  // Register.
  TrackedElementHandlerDocumentSingleton::Register(controller.get(),
                                                   {kTestElementIdentifier1});

  // Now should be able to get the value.
  auto handler = future.Get();
  ASSERT_TRUE(handler);
  EXPECT_EQ(web_contents(), handler->web_contents());

  // Retrieving again should return the same handler.
  base::test::TestFuture<base::WeakPtr<TrackedElementHandler>> future2;
  TrackedElementHandlerDocumentSingleton::GetOrCreateAsync(
      main_rfh(), future2.GetCallback());
  EXPECT_EQ(handler.get(), future2.Get().get());
}

// Tests for RenderFrameHost association and subframe handling.
TEST_F(TrackedElementHandlerTest, MainFrameHandler) {
  mojo::Remote<tracked_element::mojom::TrackedElementHandler> remote;
  auto test_handler = std::make_unique<TrackedElementHandler>(
      web_contents(), remote.BindNewPipeAndPassReceiver(),
      ui::ElementContext::CreateFakeContextForTesting(web_contents()),
      std::vector<ui::ElementIdentifier>{kTestElementIdentifier1}, main_rfh());
  EXPECT_EQ(main_rfh(), test_handler->render_frame_host());

  remote->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  remote.FlushForTesting();

  auto* const element =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          kTestElementIdentifier1);
  ASSERT_TRUE(element);
  auto* const webui_element = element->AsA<TrackedElementWebUI>();
  ASSERT_TRUE(webui_element);
  EXPECT_EQ(gfx::ToRoundedRect(kElementBounds),
            webui_element->GetBoundsInWebContents());
  gfx::Rect expected_screen_bounds = webui_element->GetBoundsInWebContents();
  expected_screen_bounds.Offset(
      web_contents()->GetContainerBounds().OffsetFromOrigin());
  EXPECT_EQ(expected_screen_bounds, webui_element->GetScreenBounds());
}

TEST_F(TrackedElementHandlerTest, SubframeHandler) {
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();

  content::RenderFrameHost* const subframe_rfh =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  ASSERT_TRUE(subframe_rfh);

  mojo::Remote<tracked_element::mojom::TrackedElementHandler> remote;
  auto test_handler = std::make_unique<TrackedElementHandler>(
      web_contents(), remote.BindNewPipeAndPassReceiver(),
      ui::ElementContext::CreateFakeContextForTesting(web_contents()),
      std::vector<ui::ElementIdentifier>{kTestElementIdentifier1},
      subframe_rfh);
  EXPECT_EQ(subframe_rfh, test_handler->render_frame_host());

  remote->TrackedElementVisibilityChanged(
      MakeId(kTestElementIdentifier1, kTestSecondaryId1), true, kElementBounds);
  remote.FlushForTesting();

  auto* const element =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          kTestElementIdentifier1);
  ASSERT_TRUE(element);
  auto* const webui_element = element->AsA<TrackedElementWebUI>();
  ASSERT_TRUE(webui_element);

  // In test harnesses, if subframe_rfh has no view or default view, bounds
  // will calculate safely without crashing.
  const gfx::Rect bounds = webui_element->GetBoundsInWebContents();
  EXPECT_FALSE(bounds.IsEmpty());
  EXPECT_EQ(bounds.size(), gfx::ToRoundedRect(kElementBounds).size());

  UNCALLED_MOCK_CALLBACK(ui::ElementTracker::Callback, bounds_changed);
  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
          kElementBoundsChangedEvent, element->context(), bounds_changed.Get());

  // Viewport intersection updates for an unrelated subframe should not fire
  // `kElementBoundsChangedEvent`.
  content::RenderFrameHost* const other_subframe_rfh =
      content::RenderFrameHostTester::For(main_rfh())
          ->AppendChild("other_subframe");
  ASSERT_TRUE(other_subframe_rfh);
  test_handler->OnRemoteSubframeViewportIntersectionStateChanged(
      other_subframe_rfh, blink::mojom::ViewportIntersectionState());

  // Viewport intersection updates for the tracked subframe (e.g. when the
  // outer document resizes and repositions the OOPIF) should fire
  // `kElementBoundsChangedEvent`.
  EXPECT_CALL_IN_SCOPE(bounds_changed, Run(element), {
    test_handler->OnRemoteSubframeViewportIntersectionStateChanged(
        subframe_rfh, blink::mojom::ViewportIntersectionState());
  });
}

// TODO(crbug.com/40243115): add tests for element screen bounds. This requires
// an update to the TestWebContents API to fake
// WebContents::GetContainerBounds().

}  // namespace ui

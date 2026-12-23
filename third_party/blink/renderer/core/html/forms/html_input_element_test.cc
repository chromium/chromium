// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/forms/html_input_element.h"

#include <memory>

#include "components/viz/common/surfaces/tracked_element_rects.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-shared.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-blink.h"
#include "third_party/blink/public/mojom/use_counter/metrics/webdx_feature.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_keyboard_event_init.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_selection_mode.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_wheel_event_init.h"
#include "third_party/blink/renderer/core/css/css_property_names.h"
#include "third_party/blink/renderer/core/css_value_keywords.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/events/keyboard_event.h"
#include "third_party/blink/renderer/core/events/wheel_event.h"
#include "third_party/blink/renderer/core/fileapi/file_list.h"
#include "third_party/blink/renderer/core/frame/event_handler_registry.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/html/forms/date_time_chooser.h"
#include "third_party/blink/renderer/core/html/forms/date_time_chooser_client.h"
#include "third_party/blink/renderer/core/html/forms/file_input_type.h"
#include "third_party/blink/renderer/core/html/forms/html_form_element.h"
#include "third_party/blink/renderer/core/html/forms/html_option_element.h"
#include "third_party/blink/renderer/core/html/forms/listed_element.h"
#include "third_party/blink/renderer/core/html/forms/spin_button_element.h"
#include "third_party/blink/renderer/core/html/html_body_element.h"
#include "third_party/blink/renderer/core/html/html_div_element.h"
#include "third_party/blink/renderer/core/html/html_html_element.h"
#include "third_party/blink/renderer/core/html/shadow/shadow_element_names.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/input_type_names.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/testing/null_execution_context.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

using ::testing::Truly;

namespace blink {

namespace {

class PasswordResetChromeClient : public EmptyChromeClient {
 public:
  MOCK_METHOD(void,
              PasswordFieldReset,
              (HTMLInputElement & element),
              (override));
};

class RecordingDateTimeChooser final : public DateTimeChooser {
 public:
  explicit RecordingDateTimeChooser(DateTimeChooserClient* client)
      : client_(client) {}

  void EndChooser() override {
    if (!visible_) {
      return;
    }
    ++end_count_;
    visible_ = false;
    if (focus_on_end_) {
      focus_on_end_->Focus();
    }
    client_->DidEndChooser();
  }
  AXObject* RootAXObject(Element*) override { return nullptr; }
  bool IsPickerVisible() const override { return visible_; }
  void Trace(Visitor* visitor) const override {
    visitor->Trace(client_);
    visitor->Trace(focus_on_end_);
    DateTimeChooser::Trace(visitor);
  }

  void SetFocusOnEnd(Element& element) { focus_on_end_ = &element; }
  int end_count() const { return end_count_; }

 private:
  Member<DateTimeChooserClient> client_;
  Member<Element> focus_on_end_;
  int end_count_ = 0;
  bool visible_ = true;
};

class HTMLInputElementTestChromeClient : public EmptyChromeClient {
 public:
  void EnableRecordingDateTimeChooser() { record_date_time_chooser_ = true; }
  RecordingDateTimeChooser* chooser() const { return chooser_.Get(); }

  DateTimeChooser* OpenDateTimeChooser(
      LocalFrame* frame,
      DateTimeChooserClient* client,
      const DateTimeChooserParameters& parameters) override {
    if (!record_date_time_chooser_) {
      return EmptyChromeClient::OpenDateTimeChooser(frame, client, parameters);
    }
    chooser_ = MakeGarbageCollected<RecordingDateTimeChooser>(client);
    return chooser_.Get();
  }
  gfx::Rect LocalRootToScreenDIPs(const gfx::Rect& local_root_rect,
                                  const LocalFrameView* view) const override {
    return view->GetPage()->GetVisualViewport().RootFrameToViewport(
        local_root_rect);
  }
  void Trace(Visitor* visitor) const override {
    visitor->Trace(chooser_);
    ChromeClient::Trace(visitor);
  }

 private:
  Member<RecordingDateTimeChooser> chooser_;
  bool record_date_time_chooser_ = false;
};

class BlurEventCounter final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext*, Event*) override { ++count_; }
  int count() const { return count_; }

 private:
  int count_ = 0;
};

class FocusOnBlurListener final : public NativeEventListener {
 public:
  explicit FocusOnBlurListener(HTMLInputElement& target) : target_(&target) {}

  void Invoke(ExecutionContext*, Event*) override {
    // A second blur must not turn a refocus handler into an infinite loop.
    if (did_focus_) {
      return;
    }
    did_focus_ = true;
    target_->Focus();
  }
  void Trace(Visitor* visitor) const override {
    visitor->Trace(target_);
    NativeEventListener::Trace(visitor);
  }

 private:
  Member<HTMLInputElement> target_;
  bool did_focus_ = false;
};

}  // namespace

class HTMLInputElementTest : public PageTestBase {
 protected:
  void SetUp() override {
    auto* chrome_client =
        MakeGarbageCollected<HTMLInputElementTestChromeClient>();
    SetupPageWithClients(chrome_client);
    GetFrame().GetSettings()->SetDateTimeSubfieldsFocusableForTesting(true);
  }

  HTMLInputElement& TestElement() {
    Element* element = GetElementById("test");
    DCHECK(element);
    return To<HTMLInputElement>(*element);
  }

  HTMLInputElementTestChromeClient& TestChromeClient() {
    return static_cast<HTMLInputElementTestChromeClient&>(
        GetPage().GetChromeClient());
  }
};

TEST_F(HTMLInputElementTest, FilteredDataListOptionsNoList) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test>");
  EXPECT_TRUE(TestElement().FilteredDataListOptions().empty());

  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test list=dl1><datalist id=dl1></datalist>");
  EXPECT_TRUE(TestElement().FilteredDataListOptions().empty());
}

TEST_F(HTMLInputElementTest, FilteredDataListOptionsContain) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test value=BC list=dl2>"
      "<datalist id=dl2>"
      "<option>AbC DEF</option>"
      "<option>VAX</option>"
      "<option value=ghi>abc</option>"  // Match to label, not value.
      "</datalist>");
  auto options = TestElement().FilteredDataListOptions();
  EXPECT_EQ(2u, options.size());
  EXPECT_EQ("AbC DEF", options[0]->value().Utf8());
  EXPECT_EQ("ghi", options[1]->value().Utf8());

  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test value=i list=dl2>"
      "<datalist id=dl2>"
      "<option>I</option>"
      "<option>&#x0130;</option>"  // LATIN CAPITAL LETTER I WITH DOT ABOVE
      "<option>&#xFF49;</option>"  // FULLWIDTH LATIN SMALL LETTER I
      "</datalist>");
  options = TestElement().FilteredDataListOptions();
  EXPECT_EQ(2u, options.size());
  EXPECT_EQ("I", options[0]->value().Utf8());
  EXPECT_EQ(0x0130, options[1]->value()[0]);
}

TEST_F(HTMLInputElementTest, FilteredDataListOptionsForMultipleEmail) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <input id=test value='foo@example.com, tkent' list=dl3 type=email
    multiple>
    <datalist id=dl3>
    <option>keishi@chromium.org</option>
    <option>tkent@chromium.org</option>
    </datalist>
  )HTML");
  auto options = TestElement().FilteredDataListOptions();
  EXPECT_EQ(1u, options.size());
  EXPECT_EQ("tkent@chromium.org", options[0]->value().Utf8());
}

TEST_F(HTMLInputElementTest, FilteredDataListOptionsDynamicContain) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <input id=test value='40m auto reel' list=dl4>
    <datalist id=dl4>
    <option>Hozelock 10m Mini Auto Reel - 2485</option>
    <option>Hozelock Auto Reel 20m - 2401</option>
    <option>Hozelock Auto Reel 30m - 2403</option>
    <option>Hozelock Auto Reel 40m - 2595</option>
    </datalist>
  )HTML");
  auto options = TestElement().FilteredDataListOptions();
  EXPECT_EQ(1u, options.size());
  EXPECT_EQ("Hozelock Auto Reel 40m - 2595", options[0]->value().Utf8());

  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <input id=test value='autoreel' list=dl4>
    <datalist id=dl4>
    <option>Hozelock 10m Mini Auto Reel - 2485</option>
    <option>Hozelock Auto Reel 20m - 2401</option>
    <option>Hozelock Auto Reel 30m - 2403</option>
    <option>Hozelock Auto Reel 40m - 2595</option>
    </datalist>
  )HTML");
  options = TestElement().FilteredDataListOptions();
  EXPECT_EQ(4u, options.size());
  EXPECT_EQ("Hozelock 10m Mini Auto Reel - 2485", options[0]->value().Utf8());
  EXPECT_EQ("Hozelock Auto Reel 20m - 2401", options[1]->value().Utf8());
  EXPECT_EQ("Hozelock Auto Reel 30m - 2403", options[2]->value().Utf8());
  EXPECT_EQ("Hozelock Auto Reel 40m - 2595", options[3]->value().Utf8());
}

TEST_F(HTMLInputElementTest, FilteredDataListOptionsCaseFoldingSharpS) {
  // Datalist option has Eszett ("ß"), and we want to match it with "ß" input.
  // The bug was that typing "ß" (8-bit) matched the option, but copy-pasting
  // "ß" (16-bit) did not (see crbug.com/493179860 for more details).

  // Case A (Simulating Typing): Input is "ß" (8-bit), Option is "ß" (8-bit).
  // They both fold to "ß" (pre-fix) or both to "ss" (post-fix), so they match.
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <input id=test value="&#xDF;" list=dl_sharps>
    <datalist id=dl_sharps>
      <option>&#xDF;</option>
    </datalist>
  )HTML");
  auto options = TestElement().FilteredDataListOptions();
  EXPECT_EQ(1u, options.size());
  EXPECT_EQ(0xDF, options[0]->value()[0]);

  // Case B (Simulating Pasting): Input is "ß" (forced 16-bit), Option is "ß"
  // (8-bit). Previously, 16-bit input folded to "ss" but 8-bit option folded to
  // "ß", resulting in no match. With the fix, both fold to "ss" and match.
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <input id=test list=dl_sharps2>
    <datalist id=dl_sharps2>
      <option>&#xDF;</option>
    </datalist>
  )HTML");
  const UChar sharps_16bit[] = {0xDF, 0};
  TestElement().SetValue(String(sharps_16bit));
  options = TestElement().FilteredDataListOptions();
  EXPECT_EQ(1u, options.size());
  EXPECT_EQ(0xDF, options[0]->value()[0]);
}

TEST_F(HTMLInputElementTest, create) {
  auto* input = MakeGarbageCollected<HTMLInputElement>(
      GetDocument(), CreateElementFlags::ByCreateElement());
  EXPECT_EQ(nullptr, input->UserAgentShadowRoot());

  input = MakeGarbageCollected<HTMLInputElement>(
      GetDocument(), CreateElementFlags::ByParser(&GetDocument()));
  EXPECT_EQ(nullptr, input->UserAgentShadowRoot());
  input->ParserSetAttributes(Vector<Attribute, kAttributePrealloc>());
  EXPECT_EQ(nullptr, input->UserAgentShadowRoot());
}

TEST_F(HTMLInputElementTest, NoAssertWhenMovedInNewDocument) {
  ScopedNullExecutionContext execution_context;
  auto* document_without_frame =
      Document::CreateForTest(execution_context.GetExecutionContext());
  EXPECT_EQ(nullptr, document_without_frame->GetPage());
  auto* html = MakeGarbageCollected<HTMLHtmlElement>(*document_without_frame);
  html->AppendChild(
      MakeGarbageCollected<HTMLBodyElement>(*document_without_frame));

  // Create an input element with type "range" inside a document without frame.
  To<HTMLBodyElement>(html->firstChild())
      ->SetInnerHTMLWithoutTrustedTypes("<input type='range' />");
  document_without_frame->AppendChild(html);

  auto page_holder = std::make_unique<DummyPageHolder>();
  auto& document = page_holder->GetDocument();
  EXPECT_NE(nullptr, document.GetPage());

  // Put the input element inside a document with frame.
  document.body()->AppendChild(document_without_frame->body()->firstChild());

  // Remove the input element and all refs to it so it gets deleted before the
  // document.
  // The assert in |EventHandlerRegistry::updateEventHandlerTargets()| should
  // not be triggered.
  document.body()->RemoveChild(document.body()->firstChild());
}

TEST_F(HTMLInputElementTest, DefaultToolTip) {
  auto* input_without_form =
      MakeGarbageCollected<HTMLInputElement>(GetDocument());
  input_without_form->SetBooleanAttribute(html_names::kRequiredAttr, true);
  GetDocument().body()->AppendChild(input_without_form);
  EXPECT_EQ("<<ValidationValueMissing>>", input_without_form->DefaultToolTip());

  auto* form = MakeGarbageCollected<HTMLFormElement>(GetDocument());
  GetDocument().body()->AppendChild(form);
  auto* input_with_form = MakeGarbageCollected<HTMLInputElement>(GetDocument());
  input_with_form->SetBooleanAttribute(html_names::kRequiredAttr, true);
  form->AppendChild(input_with_form);
  EXPECT_EQ("<<ValidationValueMissing>>", input_with_form->DefaultToolTip());

  form->SetBooleanAttribute(html_names::kNovalidateAttr, true);
  EXPECT_EQ(String(), input_with_form->DefaultToolTip());
}

// crbug.com/589838
TEST_F(HTMLInputElementTest, ImageTypeCrash) {
  auto* input = MakeGarbageCollected<HTMLInputElement>(GetDocument());
  input->setAttribute(html_names::kTypeAttr, AtomicString("image"));
  input->EnsureFallbackContent();
  // Make sure ensurePrimaryContent() recreates UA shadow tree, and updating
  // |value| doesn't crash.
  input->EnsurePrimaryContent();
  input->setAttribute(html_names::kValueAttr, AtomicString("aaa"));
}

TEST_F(HTMLInputElementTest, RadioKeyDownDCHECKFailure) {
  // crbug.com/697286
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input type=radio name=g><input type=radio name=g>");
  auto& radio1 = To<HTMLInputElement>(*GetDocument().body()->firstChild());
  auto& radio2 = To<HTMLInputElement>(*radio1.nextSibling());
  radio1.Focus();
  // Make layout-dirty.
  radio2.setAttribute(html_names::kStyleAttr, AtomicString("position:fixed"));
  KeyboardEventInit* init = KeyboardEventInit::Create();
  init->setKey(keywords::kArrowRight);
  auto* event =
      MakeGarbageCollected<KeyboardEvent>(event_type_names::kKeydown, init);
  event->SetTrusted(true);
  radio1.DispatchEvent(*event);
  EXPECT_EQ(GetDocument().ActiveElement(), &radio2);
}

TEST_F(HTMLInputElementTest, DateTimeChooserSizeParamRespectsScale) {
  GetDocument().SetCompatibilityMode(Document::kQuirksMode);
  GetDocument().View()->GetFrame().GetPage()->GetVisualViewport().SetScale(2.f);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input type='date' style='width:200px;height:50px' />");
  UpdateAllLifecyclePhasesForTest();
  auto* input = To<HTMLInputElement>(GetDocument().body()->firstChild());

  DateTimeChooserParameters params;
  bool success = input->SetupDateTimeChooserParameters(params);
  EXPECT_TRUE(success);
  EXPECT_EQ(InputType::Type::kDate, params.type);
  EXPECT_EQ(gfx::Rect(16, 16, 400, 100), params.anchor_rect_in_screen);
}

TEST_F(HTMLInputElementTest, TemporalInputBlurReleasesHostFocus) {
  ScopedTemporalInputHostBlurForTest temporal_input_host_blur(true);
  ScopedInputMultipleFieldsUIForTest multiple_fields(true);
  ScopedInputMultipleFieldsUIWithPointerChecksForTest pointer_checks(true);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);
  GetFrame().GetSettings()->SetDateTimeSubfieldsFocusableForTesting(false);

  for (const char* type : {"date", "datetime-local", "time", "month", "week"}) {
    SCOPED_TRACE(type);
    SetBodyContent("<input id=test>");
    HTMLInputElement& input = TestElement();
    input.setAttribute(html_names::kTypeAttr, AtomicString(type));
    UpdateAllLifecyclePhasesForTest();

    auto* blur_events = MakeGarbageCollected<BlurEventCounter>();
    input.addEventListener(event_type_names::kBlur, blur_events);
    ASSERT_FALSE(
        GetDocument().body()->FastHasAttribute(html_names::kTabindexAttr));
    input.Focus();
    ASSERT_EQ(&input, GetDocument().FocusedElement());

    input.blur();
    EXPECT_NE(&input, GetDocument().FocusedElement());
    EXPECT_EQ(1, blur_events->count());
    EXPECT_FALSE(
        GetDocument().body()->FastHasAttribute(html_names::kTabindexAttr));
  }
}

TEST_F(HTMLInputElementTest, TemporalInputBlurPreservesHandlerFocus) {
  ScopedTemporalInputHostBlurForTest temporal_input_host_blur(true);
  ScopedInputMultipleFieldsUIForTest multiple_fields(true);
  ScopedInputMultipleFieldsUIWithPointerChecksForTest pointer_checks(true);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);
  GetFrame().GetSettings()->SetDateTimeSubfieldsFocusableForTesting(false);
  SetBodyContent("<input id=test type=date><input id=other>");

  HTMLInputElement& input = TestElement();
  auto& other = To<HTMLInputElement>(*GetElementById("other"));
  auto* refocus = MakeGarbageCollected<FocusOnBlurListener>(other);
  input.addEventListener(event_type_names::kBlur, refocus);
  GetDocument().body()->setAttribute(html_names::kTabindexAttr,
                                     AtomicString("7"));

  input.Focus();
  ASSERT_EQ(&input, GetDocument().FocusedElement());
  input.blur();
  EXPECT_EQ(&other, GetDocument().FocusedElement());
  EXPECT_EQ(AtomicString("7"),
            GetDocument().body()->FastGetAttribute(html_names::kTabindexAttr));
}

class HTMLInputElementTemporalBlurTest
    : public HTMLInputElementTest,
      public ::testing::WithParamInterface<bool> {};

INSTANTIATE_TEST_SUITE_P(All,
                         HTMLInputElementTemporalBlurTest,
                         ::testing::Bool());

TEST_P(HTMLInputElementTemporalBlurTest,
       TemporalInputBlurReleasesFinePointerSubfield) {
  ScopedTemporalInputHostBlurForTest temporal_input_host_blur(GetParam());
  ScopedInputMultipleFieldsUIForTest multiple_fields(true);
  ScopedInputMultipleFieldsUIWithPointerChecksForTest pointer_checks(true);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);
  SetBodyContent("<input id=test type=date>");

  HTMLInputElement& input = TestElement();
  ShadowRoot* shadow = input.UserAgentShadowRoot();
  ASSERT_TRUE(shadow);
  Element* edit = shadow->getElementById(shadow_element_names::kIdDateTimeEdit);
  ASSERT_TRUE(edit);
  Element* wrapper = ElementTraversal::FirstChild(*edit);
  ASSERT_TRUE(wrapper);
  Element* subfield = ElementTraversal::FirstChild(*wrapper);
  ASSERT_TRUE(subfield);
  auto* blur_events = MakeGarbageCollected<BlurEventCounter>();
  subfield->addEventListener(event_type_names::kBlur, blur_events);
  subfield->Focus();
  ASSERT_EQ(subfield, GetDocument().FocusedElement());

  input.blur();
  EXPECT_NE(subfield, GetDocument().FocusedElement());
  EXPECT_EQ(1, blur_events->count());
}

TEST_P(HTMLInputElementTemporalBlurTest,
       TemporalInputBlurPreservesFinePointerRefocus) {
  ScopedTemporalInputHostBlurForTest temporal_input_host_blur(GetParam());
  ScopedInputMultipleFieldsUIForTest multiple_fields(true);
  ScopedInputMultipleFieldsUIWithPointerChecksForTest pointer_checks(true);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);
  SetBodyContent("<input id=test type=date>");

  HTMLInputElement& input = TestElement();
  ShadowRoot* shadow = input.UserAgentShadowRoot();
  ASSERT_TRUE(shadow);
  Element* edit = shadow->getElementById(shadow_element_names::kIdDateTimeEdit);
  ASSERT_TRUE(edit);
  Element* wrapper = ElementTraversal::FirstChild(*edit);
  ASSERT_TRUE(wrapper);
  Element* subfield = ElementTraversal::FirstChild(*wrapper);
  ASSERT_TRUE(subfield);

  // A page can handle the composed focusout from a shadow field by focusing
  // the temporal input again. That page-chosen focus must survive blur().
  auto* refocus = MakeGarbageCollected<FocusOnBlurListener>(input);
  input.addEventListener(event_type_names::kFocusout, refocus);
  subfield->Focus();
  ASSERT_EQ(subfield, GetDocument().FocusedElement());

  input.blur();
  EXPECT_EQ(&input, GetDocument().ActiveElement());
  EXPECT_NE(nullptr, GetDocument().FocusedElement());
}

TEST_F(HTMLInputElementTest, TemporalInputBlurReleasesChooserOnlyFocus) {
  ScopedTemporalInputHostBlurForTest temporal_input_host_blur(true);
  ScopedInputMultipleFieldsUIWithPointerChecksForTest pointer_checks(false);
  ScopedInputMultipleFieldsUIForTest multiple_fields(false);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);
  SetBodyContent("<input id=test type=date>");

  HTMLInputElement& input = TestElement();
  auto* blur_events = MakeGarbageCollected<BlurEventCounter>();
  input.addEventListener(event_type_names::kBlur, blur_events);
  input.Focus();
  ASSERT_EQ(&input, GetDocument().FocusedElement());

  input.blur();
  EXPECT_NE(&input, GetDocument().FocusedElement());
  EXPECT_EQ(1, blur_events->count());
}

TEST_F(HTMLInputElementTest, TemporalInputBlurClosesOpenMultipleFieldsPicker) {
  ScopedTemporalInputHostBlurForTest temporal_input_host_blur(true);
  ScopedInputMultipleFieldsUIForTest multiple_fields(true);
  ScopedInputMultipleFieldsUIWithPointerChecksForTest pointer_checks(true);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);
  GetFrame().GetSettings()->SetDateTimeSubfieldsFocusableForTesting(false);
  SetBodyContent("<input id=test type=date>");
  UpdateAllLifecyclePhasesForTest();

  HTMLInputElement& input = TestElement();
  auto* blur_events = MakeGarbageCollected<BlurEventCounter>();
  input.addEventListener(event_type_names::kBlur, blur_events);
  input.Focus();
  ASSERT_EQ(&input, GetDocument().FocusedElement());

  TestChromeClient().EnableRecordingDateTimeChooser();
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::blink::UserActivationNotificationType::kInteraction);
  input.showPicker(ASSERT_NO_EXCEPTION);
  RecordingDateTimeChooser* chooser = TestChromeClient().chooser();
  ASSERT_TRUE(chooser);
  ASSERT_TRUE(input.IsPickerVisible());

  input.blur();
  EXPECT_EQ(1, chooser->end_count());
  EXPECT_FALSE(input.IsPickerVisible());
  EXPECT_NE(&input, GetDocument().FocusedElement());
  EXPECT_EQ(1, blur_events->count());
  EXPECT_FALSE(
      GetDocument().body()->FastHasAttribute(html_names::kTabindexAttr));
}

TEST_P(HTMLInputElementTemporalBlurTest,
       TemporalInputBlurPreservesChooserCloseFocus) {
  ScopedTemporalInputHostBlurForTest temporal_input_host_blur(GetParam());
  ScopedInputMultipleFieldsUIForTest multiple_fields(true);
  ScopedInputMultipleFieldsUIWithPointerChecksForTest pointer_checks(true);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);
  GetFrame().GetSettings()->SetDateTimeSubfieldsFocusableForTesting(false);
  SetBodyContent("<input id=test type=date><input id=other>");
  UpdateAllLifecyclePhasesForTest();

  HTMLInputElement& input = TestElement();
  auto& other = To<HTMLInputElement>(*GetElementById("other"));
  auto* blur_events = MakeGarbageCollected<BlurEventCounter>();
  input.addEventListener(event_type_names::kBlur, blur_events);
  GetDocument().body()->setAttribute(html_names::kTabindexAttr,
                                     AtomicString("7"));
  input.Focus();
  ASSERT_EQ(&input, GetDocument().FocusedElement());

  TestChromeClient().EnableRecordingDateTimeChooser();
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::blink::UserActivationNotificationType::kInteraction);
  input.showPicker(ASSERT_NO_EXCEPTION);
  RecordingDateTimeChooser* chooser = TestChromeClient().chooser();
  ASSERT_TRUE(chooser);
  ASSERT_TRUE(input.IsPickerVisible());
  chooser->SetFocusOnEnd(other);

  input.blur();
  EXPECT_EQ(1, chooser->end_count());
  EXPECT_FALSE(input.IsPickerVisible());
  EXPECT_EQ(&other, GetDocument().FocusedElement());
  EXPECT_EQ(1, blur_events->count());
  EXPECT_EQ(AtomicString("7"),
            GetDocument().body()->FastGetAttribute(html_names::kTabindexAttr));
}

TEST_P(HTMLInputElementTemporalBlurTest,
       TemporalInputBlurPreservesChooserCloseShadowFocus) {
  ScopedTemporalInputHostBlurForTest temporal_input_host_blur(GetParam());
  ScopedInputMultipleFieldsUIForTest multiple_fields(true);
  ScopedInputMultipleFieldsUIWithPointerChecksForTest pointer_checks(true);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);
  GetFrame().GetSettings()->SetDateTimeSubfieldsFocusableForTesting(false);
  SetBodyContent("<input id=test type=date>");
  UpdateAllLifecyclePhasesForTest();

  HTMLInputElement& input = TestElement();
  ShadowRoot* shadow = input.UserAgentShadowRoot();
  ASSERT_TRUE(shadow);
  Element* edit = shadow->getElementById(shadow_element_names::kIdDateTimeEdit);
  ASSERT_TRUE(edit);
  Element* wrapper = ElementTraversal::FirstChild(*edit);
  ASSERT_TRUE(wrapper);
  Element* subfield = ElementTraversal::FirstChild(*wrapper);
  ASSERT_TRUE(subfield);
  input.Focus();
  ASSERT_EQ(&input, GetDocument().FocusedElement());

  // If subfields become focusable while the host is focused, the chooser's
  // close callback can focus a shadow subfield.
  GetFrame().GetSettings()->SetDateTimeSubfieldsFocusableForTesting(true);
  ASSERT_TRUE(subfield->IsFocusable());
  TestChromeClient().EnableRecordingDateTimeChooser();
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::blink::UserActivationNotificationType::kInteraction);
  input.showPicker(ASSERT_NO_EXCEPTION);
  RecordingDateTimeChooser* chooser = TestChromeClient().chooser();
  ASSERT_TRUE(chooser);
  ASSERT_TRUE(input.IsPickerVisible());
  chooser->SetFocusOnEnd(*subfield);

  input.blur();
  EXPECT_EQ(1, chooser->end_count());
  EXPECT_FALSE(input.IsPickerVisible());
  EXPECT_EQ(subfield, GetDocument().FocusedElement());
  EXPECT_EQ(&input, GetDocument().ActiveElement());
}

TEST_F(HTMLInputElementTest, TemporalInputBlurClosesOpenChooserOnlyPicker) {
  ScopedTemporalInputHostBlurForTest temporal_input_host_blur(true);
  ScopedInputMultipleFieldsUIWithPointerChecksForTest pointer_checks(false);
  ScopedInputMultipleFieldsUIForTest multiple_fields(false);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);
  SetBodyContent("<input id=test type=date>");
  UpdateAllLifecyclePhasesForTest();

  HTMLInputElement& input = TestElement();
  auto* blur_events = MakeGarbageCollected<BlurEventCounter>();
  input.addEventListener(event_type_names::kBlur, blur_events);
  input.Focus();
  ASSERT_EQ(&input, GetDocument().FocusedElement());

  TestChromeClient().EnableRecordingDateTimeChooser();
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::blink::UserActivationNotificationType::kInteraction);
  input.showPicker(ASSERT_NO_EXCEPTION);
  RecordingDateTimeChooser* chooser = TestChromeClient().chooser();
  ASSERT_TRUE(chooser);
  ASSERT_TRUE(input.IsPickerVisible());

  input.blur();
  EXPECT_EQ(1, chooser->end_count());
  EXPECT_FALSE(input.IsPickerVisible());
  EXPECT_NE(&input, GetDocument().FocusedElement());
  EXPECT_EQ(1, blur_events->count());
  EXPECT_FALSE(
      GetDocument().body()->FastHasAttribute(html_names::kTabindexAttr));
}

TEST_F(HTMLInputElementTest,
       TemporalInputBlurDisabledPreservesMultipleFieldsHostFocus) {
  ScopedTemporalInputHostBlurForTest temporal_input_host_blur(false);
  ScopedInputMultipleFieldsUIForTest multiple_fields(true);
  ScopedInputMultipleFieldsUIWithPointerChecksForTest pointer_checks(true);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);
  GetFrame().GetSettings()->SetDateTimeSubfieldsFocusableForTesting(false);

  for (bool open_picker : {false, true}) {
    SCOPED_TRACE(open_picker);
    SetBodyContent("<input id=test type=date>");
    UpdateAllLifecyclePhasesForTest();

    HTMLInputElement& input = TestElement();
    auto* blur_events = MakeGarbageCollected<BlurEventCounter>();
    input.addEventListener(event_type_names::kBlur, blur_events);
    input.Focus();
    ASSERT_EQ(&input, GetDocument().FocusedElement());

    RecordingDateTimeChooser* chooser = nullptr;
    if (open_picker) {
      TestChromeClient().EnableRecordingDateTimeChooser();
      LocalFrame::NotifyUserActivation(
          &GetFrame(),
          mojom::blink::UserActivationNotificationType::kInteraction);
      input.showPicker(ASSERT_NO_EXCEPTION);
      chooser = TestChromeClient().chooser();
      ASSERT_TRUE(chooser);
      ASSERT_TRUE(input.IsPickerVisible());
    }

    input.blur();
    EXPECT_EQ(&input, GetDocument().FocusedElement());
    EXPECT_EQ(0, blur_events->count());
    EXPECT_FALSE(input.IsPickerVisible());
    if (chooser) {
      EXPECT_EQ(1, chooser->end_count());
    }
  }
}

TEST_F(HTMLInputElementTest,
       TemporalInputBlurDisabledPreservesChooserOnlyHostFocus) {
  ScopedTemporalInputHostBlurForTest temporal_input_host_blur(false);
  ScopedInputMultipleFieldsUIWithPointerChecksForTest pointer_checks(false);
  ScopedInputMultipleFieldsUIForTest multiple_fields(false);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);

  for (bool open_picker : {false, true}) {
    SCOPED_TRACE(open_picker);
    SetBodyContent("<input id=test type=date>");
    UpdateAllLifecyclePhasesForTest();

    HTMLInputElement& input = TestElement();
    auto* blur_events = MakeGarbageCollected<BlurEventCounter>();
    input.addEventListener(event_type_names::kBlur, blur_events);
    input.Focus();
    ASSERT_EQ(&input, GetDocument().FocusedElement());

    RecordingDateTimeChooser* chooser = nullptr;
    if (open_picker) {
      TestChromeClient().EnableRecordingDateTimeChooser();
      LocalFrame::NotifyUserActivation(
          &GetFrame(),
          mojom::blink::UserActivationNotificationType::kInteraction);
      input.showPicker(ASSERT_NO_EXCEPTION);
      chooser = TestChromeClient().chooser();
      ASSERT_TRUE(chooser);
      ASSERT_TRUE(input.IsPickerVisible());
    }

    input.blur();
    EXPECT_EQ(&input, GetDocument().FocusedElement());
    EXPECT_EQ(0, blur_events->count());
    EXPECT_FALSE(input.IsPickerVisible());
    if (chooser) {
      EXPECT_EQ(1, chooser->end_count());
    }
  }
}

TEST_F(HTMLInputElementTest, StepDownOverflow) {
  auto* input = MakeGarbageCollected<HTMLInputElement>(GetDocument());
  input->setAttribute(html_names::kTypeAttr, AtomicString("date"));
  input->setAttribute(html_names::kMinAttr, AtomicString("2010-02-10"));
  input->setAttribute(html_names::kStepAttr,
                      AtomicString("9223372036854775556"));
  // InputType::ApplyStep() should not pass an out-of-range value to
  // SetValueAsDecimal, and blink::MsToYear() should not cause a DCHECK failure.
  input->stepDown(1, ASSERT_NO_EXCEPTION);
}

TEST_F(HTMLInputElementTest, StepDownDefaultToMin) {
  AtomicString min_attr_value("7");

  auto* input = MakeGarbageCollected<HTMLInputElement>(GetDocument());
  input->setAttribute(html_names::kTypeAttr, AtomicString("number"));
  input->setAttribute(html_names::kMinAttr, min_attr_value);

  EXPECT_TRUE(input->Value().empty());

  input->stepDown(1, ASSERT_NO_EXCEPTION);

  // stepDown() should default to min value when the input has no initial value.
  EXPECT_EQ(min_attr_value, input->Value());
}

TEST_F(HTMLInputElementTest, CheckboxHasNoShadowRoot) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input type='checkbox' />");
  auto* input = To<HTMLInputElement>(GetDocument().body()->firstChild());
  EXPECT_EQ(nullptr, input->UserAgentShadowRoot());
}

TEST_F(HTMLInputElementTest, SwitchShadowTreeCreatedLazily) {
  ScopedHTMLSwitchAttributeForTest switch_attribute(true);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test type=checkbox switch>");
  auto& input = TestElement();
  EXPECT_EQ(nullptr, input.UserAgentShadowRoot());

  UpdateAllLifecyclePhasesForTest();

  ASSERT_NE(nullptr, input.UserAgentShadowRoot());
  auto* track = input.UserAgentShadowRoot()->firstChild();
  ASSERT_NE(nullptr, track);
  EXPECT_NE(nullptr, track->firstChild());
}

TEST_F(HTMLInputElementTest, SwitchAttributeValuePreservesShadowTree) {
  ScopedHTMLSwitchAttributeForTest switch_attribute(true);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test type=checkbox switch>");
  UpdateAllLifecyclePhasesForTest();
  auto& input = TestElement();
  ASSERT_NE(nullptr, input.UserAgentShadowRoot());
  auto* track = input.UserAgentShadowRoot()->firstChild();
  ASSERT_NE(nullptr, track);
  auto* thumb = track->firstChild();
  ASSERT_NE(nullptr, thumb);

  input.setAttribute(html_names::kSwitchAttr, AtomicString("switch"));
  EXPECT_EQ(track, input.UserAgentShadowRoot()->firstChild());
  EXPECT_EQ(thumb, track->firstChild());

  input.setAttribute(html_names::kSwitchAttr, g_empty_atom);
  EXPECT_EQ(track, input.UserAgentShadowRoot()->firstChild());
  EXPECT_EQ(thumb, track->firstChild());

  input.removeAttribute(html_names::kSwitchAttr);
  EXPECT_EQ(nullptr, input.UserAgentShadowRoot()->firstChild());

  input.setAttribute(html_names::kSwitchAttr, g_empty_atom);
  EXPECT_NE(nullptr, input.UserAgentShadowRoot()->firstChild());
  EXPECT_NE(track, input.UserAgentShadowRoot()->firstChild());
}

class HTMLInputElementSwitchUseCounterTest
    : public HTMLInputElementTest,
      public ::testing::WithParamInterface<bool> {};

INSTANTIATE_TEST_SUITE_P(All,
                         HTMLInputElementSwitchUseCounterTest,
                         ::testing::Bool());

TEST_P(HTMLInputElementSwitchUseCounterTest, Parsed) {
  ScopedHTMLSwitchAttributeForTest switch_attribute(GetParam());
  SetBodyContent("<input id=test type=checkbox switch>");
  EXPECT_EQ(GetParam(), GetDocument().IsWebDXFeatureCounted(
                            mojom::blink::WebDXFeature::kSwitchControl));
}

TEST_P(HTMLInputElementSwitchUseCounterTest, ParsedSwitchBeforeType) {
  ScopedHTMLSwitchAttributeForTest switch_attribute(GetParam());
  SetBodyContent("<input id=test switch type=checkbox>");
  EXPECT_EQ(GetParam(), GetDocument().IsWebDXFeatureCounted(
                            mojom::blink::WebDXFeature::kSwitchControl));
}

TEST_P(HTMLInputElementSwitchUseCounterTest, AttributeAdded) {
  ScopedHTMLSwitchAttributeForTest switch_attribute(GetParam());
  SetBodyContent("<input id=test type=checkbox>");
  EXPECT_FALSE(GetDocument().IsWebDXFeatureCounted(
      mojom::blink::WebDXFeature::kSwitchControl));

  TestElement().setAttribute(html_names::kSwitchAttr, g_empty_atom);
  EXPECT_EQ(GetParam(), GetDocument().IsWebDXFeatureCounted(
                            mojom::blink::WebDXFeature::kSwitchControl));
}

TEST_P(HTMLInputElementSwitchUseCounterTest, TypeChanged) {
  ScopedHTMLSwitchAttributeForTest switch_attribute(GetParam());
  SetBodyContent("<input id=test switch>");
  EXPECT_FALSE(GetDocument().IsWebDXFeatureCounted(
      mojom::blink::WebDXFeature::kSwitchControl));

  TestElement().setAttribute(html_names::kTypeAttr, AtomicString("checkbox"));
  EXPECT_EQ(GetParam(), GetDocument().IsWebDXFeatureCounted(
                            mojom::blink::WebDXFeature::kSwitchControl));
}

TEST_F(HTMLInputElementTest, ChangingInputTypeCausesShadowRootToBeCreated) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input type='checkbox' />");
  auto* input = To<HTMLInputElement>(GetDocument().body()->firstChild());
  EXPECT_EQ(nullptr, input->UserAgentShadowRoot());
  input->setAttribute(html_names::kTypeAttr, AtomicString("text"));
  EXPECT_NE(nullptr, input->UserAgentShadowRoot());
}

TEST_F(HTMLInputElementTest, RepaintAfterClearingFile) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input type='file' />");
  auto* input = To<HTMLInputElement>(GetDocument().body()->firstChild());

  FileChooserFileInfoList files;
  files.push_back(CreateFileChooserFileInfoNative("/native/path/native-file",
                                                  "display-name"));
  auto* execution_context = MakeGarbageCollected<NullExecutionContext>();
  FileList* list = FileInputType::CreateFileList(*execution_context, files,
                                                 base::FilePath());
  ASSERT_TRUE(list);
  EXPECT_EQ(1u, list->length());

  input->setFiles(list);
  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(input->GetLayoutObject());
  EXPECT_FALSE(input->GetLayoutObject()->ShouldCheckForPaintInvalidation());

  input->SetValue("");
  GetDocument().UpdateStyleAndLayoutTree();

  ASSERT_TRUE(input->GetLayoutObject());
  EXPECT_TRUE(input->GetLayoutObject()->ShouldCheckForPaintInvalidation());
  execution_context->NotifyContextDestroyed();
}

TEST_F(HTMLInputElementTest, UpdateTypeDcheck) {
  Document& doc = GetDocument();
  // Removing <body> is required to reproduce the issue.
  doc.body()->remove();
  Element* input = doc.CreateRawElement(html_names::kInputTag);
  doc.documentElement()->appendChild(input);
  input->Focus();
  input->setAttribute(html_names::kTypeAttr, AtomicString("radio"));
  // Test succeeds if the above setAttribute() didn't trigger a DCHECK failure
  // in Document::UpdateFocusAppearanceAfterLayout().
}

TEST_F(HTMLInputElementTest, LazilyCreateShadowTree) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes("<input/>");
  auto* input = To<HTMLInputElement>(GetDocument().body()->firstChild());
  ASSERT_TRUE(input);
  EXPECT_FALSE(IsShadowHost(*input));
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(IsShadowHost(*input));
}

TEST_F(HTMLInputElementTest, LazilyCreateShadowTreeWithPlaceholder) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input placeholder='x'/>");
  auto* input = To<HTMLInputElement>(GetDocument().body()->firstChild());
  ASSERT_TRUE(input);
  EXPECT_FALSE(IsShadowHost(*input));
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(IsShadowHost(*input));
}

TEST_F(HTMLInputElementTest, LazilyCreateShadowTreeWithValue) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes("<input value='x'/>");
  auto* input = To<HTMLInputElement>(GetDocument().body()->firstChild());
  ASSERT_TRUE(input);
  EXPECT_FALSE(IsShadowHost(*input));
}

// Tests that HasBeenPasswordField() remains true as the form control type
// changes, until it changes to a non-text form control type.
TEST_F(HTMLInputElementTest, HasBeenPasswordField) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes("<input>");
  auto* input = To<HTMLInputElement>(GetDocument().body()->firstChild());
  ASSERT_TRUE(input);
  EXPECT_FALSE(input->HasBeenPasswordField());
  input->setType(input_type_names::kPassword);
  EXPECT_TRUE(input->HasBeenPasswordField());
  input->setType(input_type_names::kText);
  EXPECT_TRUE(input->HasBeenPasswordField());
  input->setType(input_type_names::kNumber);
  EXPECT_TRUE(input->HasBeenPasswordField());
  input->setType(input_type_names::kCheckbox);
  EXPECT_FALSE(input->HasBeenPasswordField());

  // MaybeSetHasBeenPasswordField() only has an effect on IsTextType() elements.
  input->setType(input_type_names::kUrl);
  EXPECT_FALSE(input->HasBeenPasswordField());
  input->MaybeSetHasBeenPasswordField();
  EXPECT_TRUE(input->HasBeenPasswordField());
  input->setType(input_type_names::kRadio);
  EXPECT_FALSE(input->HasBeenPasswordField());
  input->MaybeSetHasBeenPasswordField();
  EXPECT_FALSE(input->HasBeenPasswordField());
}

// The "has been password" latches must survive cloning even after the revealed
// element's type attribute is no longer "password".
TEST_F(HTMLInputElementTest, CloneKeepsHasBeenPasswordLatches) {
  ScopedAIPageContentTrackedElementsPasswordForTest scoped_feature(true);
  viz::TrackedElementFeature tracking_feature =
      viz::TrackedElementFeature::kPasswordTracking;
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input type=password><input type=text><input type=text>");
  auto* password = To<HTMLInputElement>(GetDocument().body()->firstChild());
  password->SetValue("secret");
  password->setType(input_type_names::kText);
  ASSERT_TRUE(password->HasBeenPasswordField());
  auto& password_clone = To<HTMLInputElement>(password->CloneWithoutChildren());
  EXPECT_TRUE(password_clone.HasBeenPasswordField());
  EXPECT_TRUE(password_clone.GetTrackedElementSubRect(tracking_feature));

  auto* js = To<HTMLInputElement>(password->nextSibling());
  js->SetValue("****a");
  js->SetValue("secret");
  ASSERT_TRUE(js->HasBeenHeuristicCustomPasswordJS());
  auto& js_clone = To<HTMLInputElement>(js->CloneWithoutChildren());
  EXPECT_TRUE(js_clone.HasBeenHeuristicCustomPasswordJS());
  EXPECT_TRUE(js_clone.GetTrackedElementSubRect(tracking_feature));

  auto* css = To<HTMLInputElement>(GetDocument().body()->lastChild());
  css->SetValue("secret");
  css->setAttribute(html_names::kStyleAttr,
                    AtomicString("-webkit-text-security: disc;"));
  UpdateAllLifecyclePhasesForTest();
  css->removeAttribute(html_names::kStyleAttr);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(css->HasBeenHeuristicCustomPasswordCSS());
  auto& css_clone = To<HTMLInputElement>(css->CloneWithoutChildren());
  EXPECT_TRUE(css_clone.HasBeenHeuristicCustomPasswordCSS());
  EXPECT_TRUE(css_clone.GetTrackedElementSubRect(tracking_feature));
}

TEST_F(HTMLInputElementTest, HeuristicCustomPasswordDetectionCSS) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test type=text value='abc'>");
  auto& input = TestElement();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(input.HasBeenHeuristicCustomPasswordCSS());

  // Applying -webkit-text-security should trigger detection.
  input.setAttribute(html_names::kStyleAttr,
                     AtomicString("-webkit-text-security: disc;"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(input.HasBeenHeuristicCustomPasswordCSS());

  // Removing the style should not clear the "has ever been" state.
  input.removeAttribute(html_names::kStyleAttr);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(input.HasBeenHeuristicCustomPasswordCSS());
}

TEST_F(HTMLInputElementTest, HeuristicCustomPasswordDetectionCSSFromAttribute) {
  // Detection during parsing/attribute setting.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test type=text value='abc' style='-webkit-text-security: "
      "disc;'>");
  UpdateAllLifecyclePhasesForTest();
  auto& input = TestElement();
  EXPECT_TRUE(input.HasBeenHeuristicCustomPasswordCSS());
}

TEST_F(HTMLInputElementTest, HeuristicCustomPasswordDetectionJS) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test type=text>");
  auto& input = TestElement();

  // Programmatic value change to a masked pattern.
  input.SetValue("****a");
  EXPECT_TRUE(input.HasBeenHeuristicCustomPasswordJS());
}

TEST_F(HTMLInputElementTest, HeuristicCustomPasswordDetectionJSFromAttribute) {
  // Detection during parsing/attribute setting.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test type=text value='****a'>");
  UpdateAllLifecyclePhasesForTest();
  auto& input = TestElement();
  EXPECT_TRUE(input.HasBeenHeuristicCustomPasswordJS());
}

TEST_F(HTMLInputElementTest, HeuristicCustomPasswordFieldJSTypeChange) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test type=text>");
  auto& input = TestElement();

  // Programmatic value change to a masked pattern.
  input.SetValue("****a");
  EXPECT_TRUE(input.HasBeenHeuristicCustomPasswordJS());

  // Change type to a non-text control (e.g., checkbox). This should clear the
  // heuristic state to align with native behavior.
  input.setType(input_type_names::kCheckbox);
  EXPECT_FALSE(input.HasBeenHeuristicCustomPasswordJS());

  // Change type back to text. The heuristic should be re-evaluated. Since the
  // value "•••••" is still there, it should be identified again.
  input.setType(input_type_names::kText);
  EXPECT_TRUE(input.HasBeenHeuristicCustomPasswordJS());
}

TEST_F(HTMLInputElementTest, HeuristicCustomPasswordFieldCSSTypeChange) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test type=text value='abc'>");
  auto& input = TestElement();

  input.setAttribute(html_names::kStyleAttr,
                     AtomicString("-webkit-text-security: disc;"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(input.HasBeenHeuristicCustomPasswordCSS());

  // Changing type to a non-text control (e.g., checkbox) should not clear the
  // "has ever been" state.
  input.setType(input_type_names::kCheckbox);
  EXPECT_TRUE(input.HasBeenHeuristicCustomPasswordCSS());
}

struct PasswordFieldResetParam {
  const char* new_type;
  const char* temporary_value;
  bool expected_call = true;
};

class HTMLInputElementPasswordFieldResetTest
    : public HTMLInputElementTest,
      public ::testing::WithParamInterface<PasswordFieldResetParam> {
 protected:
  void SetUp() override {
    chrome_client_ = MakeGarbageCollected<PasswordResetChromeClient>();
    SetupPageWithClients(chrome_client_);
  }

  PasswordResetChromeClient& chrome_client() { return *chrome_client_; }

 private:
  Persistent<PasswordResetChromeClient> chrome_client_;
};

// Tests that PasswordFieldReset() is (only) called for empty fields. This is
// particularly relevant for field types where setValue("") does not imply
// value().IsEmpty(), such as <input type="range"> (see crbug.com/1265130).
TEST_P(HTMLInputElementPasswordFieldResetTest, PasswordFieldReset) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test type=password>");
  GetDocument().UpdateStyleAndLayoutTree();

  TestElement().setType(AtomicString(GetParam().new_type));
  GetDocument().UpdateStyleAndLayoutTree();

  TestElement().SetValue(GetParam().temporary_value);
  GetDocument().UpdateStyleAndLayoutTree();

  EXPECT_CALL(chrome_client(),
              PasswordFieldReset(Truly([this](const HTMLInputElement& e) {
                return e.isSameNode(&TestElement()) && e.Value().empty();
              })))
      .Times(GetParam().expected_call ? 1 : 0);
  TestElement().SetValue("");
  GetDocument().UpdateStyleAndLayoutTree();
}

INSTANTIATE_TEST_SUITE_P(
    HTMLInputElementTest,
    HTMLInputElementPasswordFieldResetTest,
    ::testing::Values(PasswordFieldResetParam{"password", "some_value", true},
                      PasswordFieldResetParam{"text", "some_value", true},
                      PasswordFieldResetParam{"range", "51", false}));

TEST_F(HTMLInputElementTest, TrackPasswordTrackingElementRect) {
  ScopedAIPageContentTrackedElementsPasswordForTest scoped_feature(true);

  viz::TrackedElementFeature tracking_feature =
      viz::TrackedElementFeature::kPasswordTracking;

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test type=password value='abc'>");
  auto* input = To<HTMLInputElement>(GetDocument().body()->firstChild());
  ASSERT_TRUE(input);

  EXPECT_TRUE(input->GetTrackedElementSubRect(tracking_feature));

  input->setType(input_type_names::kCheckbox);
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_FALSE(input->GetTrackedElementSubRect(tracking_feature));

  input->setType(input_type_names::kPassword);
  GetDocument().UpdateStyleAndLayoutTree();
  // value is still "abc", so it should track.
  EXPECT_TRUE(input->GetTrackedElementSubRect(tracking_feature));

  input->SetValue(AtomicString(""));
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_FALSE(input->GetTrackedElementSubRect(tracking_feature));

  input->SetValue(AtomicString("def"));
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(input->GetTrackedElementSubRect(tracking_feature));
}

TEST_F(HTMLInputElementTest,
       TrackPasswordTrackingElementRectJSHeuristicTypeChange) {
  ScopedAIPageContentTrackedElementsPasswordForTest scoped_feature(true);

  viz::TrackedElementFeature tracking_feature =
      viz::TrackedElementFeature::kPasswordTracking;

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test type=text>");
  auto& input = TestElement();
  GetDocument().UpdateStyleAndLayoutTree();

  // Programmatic value change to a masked pattern triggers tracking.
  input.SetValue("****a");
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(input.GetTrackedElementSubRect(tracking_feature));

  // Changing to a non-text field should stop tracking.
  input.setType(input_type_names::kCheckbox);
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_FALSE(input.GetTrackedElementSubRect(tracking_feature));

  // Changing back to text should resume tracking.
  input.setType(input_type_names::kText);
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(input.GetTrackedElementSubRect(tracking_feature));
}

TEST_F(HTMLInputElementTest, SpinButtonWheelBlocks) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test type=number min=0 max=2 value=1>");
  GetDocument().UpdateStyleAndLayoutTree();

  auto& input = TestElement();
  input.Focus();
  auto* shadow_root = input.UserAgentShadowRoot();
  ASSERT_TRUE(shadow_root);
  auto* spin_button = DynamicTo<SpinButtonElement>(
      shadow_root->getElementById(shadow_element_names::kIdSpinButton));
  ASSERT_TRUE(spin_button);

  EventHandlerRegistry& registry =
      GetDocument().GetFrame()->GetEventHandlerRegistry();
  const auto* targets =
      registry.EventHandlerTargets(EventHandlerRegistry::kWheelEventBlocking);
  EXPECT_TRUE(targets->Contains(&input));

  // Wheel event to step up (value goes from 1 to 2).
  WheelEventInit* init = WheelEventInit::Create();
  init->setWheelDeltaY(120);
  WheelEvent* event = WheelEvent::Create(event_type_names::kWheel, init);
  spin_button->ForwardEvent(*event);
  EXPECT_TRUE(event->DefaultHandled());
  EXPECT_EQ("2", input.Value());

  // Wheel event to step up again (value cannot change, already at max 2).
  WheelEvent* event2 = WheelEvent::Create(event_type_names::kWheel, init);
  spin_button->ForwardEvent(*event2);
  EXPECT_TRUE(event2->DefaultHandled());
  EXPECT_EQ("2", input.Value());

  // Changing input type to 'text' should unregister it from
  // kWheelEventBlocking.
  input.setType(input_type_names::kText);
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_FALSE(targets->Contains(&input));

  // Changing input type back to 'number' should re-register it (since it is
  // still focused).
  input.setType(input_type_names::kNumber);
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(targets->Contains(&input));

  // Blurring the input should unregister it.
  input.blur();
  EXPECT_FALSE(targets->Contains(&input));

  // Focusing the input should re-register it.
  input.Focus();
  EXPECT_TRUE(targets->Contains(&input));

  // Making the input read-only should unregister it.
  input.SetBooleanAttribute(html_names::kReadonlyAttr, true);
  EXPECT_FALSE(targets->Contains(&input));

  // Making the input read-write should re-register it.
  input.SetBooleanAttribute(html_names::kReadonlyAttr, false);
  EXPECT_TRUE(targets->Contains(&input));

  // Removing the input from the DOM (triggering DetachLayoutTree) should
  // unregister it.
  input.remove();
  EXPECT_FALSE(targets->Contains(&input));
}

TEST_F(HTMLInputElementTest, SuggestedValueFontFamilyIsGeneric) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes("<input id=test>");
  HTMLInputElement& input = TestElement();
  UpdateAllLifecyclePhasesForTest();

  input.SetSuggestedValue("preview");
  UpdateAllLifecyclePhasesForTest();

  HTMLElement* placeholder = input.PlaceholderElement();
  ASSERT_TRUE(placeholder);
  const ComputedStyle* style = placeholder->GetComputedStyle();
  ASSERT_TRUE(style);
  EXPECT_TRUE(style->GetFontDescription().Family().FamilyIsGeneric());
}

TEST_F(HTMLInputElementTest,
       RecreatedPlaceholderWithSuggestedValueIsNotAuthorStyled) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style>input::placeholder { font-family: author-font; }</style>"
      "<input id=test>");
  HTMLInputElement& input = TestElement();
  UpdateAllLifecyclePhasesForTest();

  input.SetSuggestedValue("preview");
  input.setAttribute(html_names::kTypeAttr, input_type_names::kPassword);
  // Recreates the placeholder element in the new shadow tree.
  input.setAttribute(html_names::kPlaceholderAttr, AtomicString("hint"));
  UpdateAllLifecyclePhasesForTest();

  HTMLElement* placeholder = input.PlaceholderElement();
  ASSERT_TRUE(placeholder);
  EXPECT_EQ(shadow_element_names::kPseudoInternalInputSuggested,
            placeholder->ShadowPseudoId());
  const ComputedStyle* style = placeholder->GetComputedStyle();
  ASSERT_TRUE(style);
  EXPECT_TRUE(style->GetFontDescription().Family().FamilyIsGeneric());
}

TEST_F(HTMLInputElementTest, SetCheckedForBindingClearsSuggestedValue) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes("<input id=test>");
  HTMLInputElement& input = TestElement();
  input.SetSuggestedValue("preview");
  input.SetAutofillState(WebAutofillState::kPreviewed);
  EXPECT_EQ("preview", input.SuggestedValue());
  EXPECT_EQ(WebAutofillState::kPreviewed, input.GetAutofillState());

  input.setCheckedForBinding(false);
  EXPECT_TRUE(input.SuggestedValue().empty());
  EXPECT_EQ(WebAutofillState::kNotFilled, input.GetAutofillState());
}

class HTMLInputElementIndeterminateTest
    : public HTMLInputElementTest,
      public ::testing::WithParamInterface<bool> {};

INSTANTIATE_TEST_SUITE_P(All,
                         HTMLInputElementIndeterminateTest,
                         ::testing::Bool());

TEST_P(HTMLInputElementIndeterminateTest,
       ResetIndeterminateCheckboxUseCounter) {
  const bool defaultIndeterminateEnabled = GetParam();
  ScopedInputDefaultIndeterminateAttributeForTest scoped_feature(
      defaultIndeterminateEnabled);
  SetBodyContent("<form id=form><input id=test type=checkbox></form>");
  auto* form = To<HTMLFormElement>(GetElementById("form"));
  const auto feature = WebFeature::kHTMLInputElementResetIndeterminateCheckbox;
  EXPECT_FALSE(GetDocument().IsUseCounted(feature));

  form->reset();
  EXPECT_FALSE(GetDocument().IsUseCounted(feature));
  EXPECT_FALSE(TestElement().indeterminate());

  TestElement().setIndeterminate(true);
  EXPECT_FALSE(GetDocument().IsUseCounted(feature));
  EXPECT_TRUE(TestElement().indeterminate());

  // After reset, input will be indeterminate only if the feature is disabled.
  form->reset();
  EXPECT_TRUE(GetDocument().IsUseCounted(feature));
  EXPECT_EQ(!defaultIndeterminateEnabled, TestElement().indeterminate());
}

TEST_F(HTMLInputElementTest, DefaultIndeterminateAttributeEnabled) {
  ScopedInputDefaultIndeterminateAttributeForTest scoped_feature(true);
  SetBodyContent("<input id=test type=checkbox defaultindeterminate>");
  EXPECT_TRUE(TestElement().indeterminate());
  EXPECT_TRUE(GetDocument().IsWebDXFeatureCounted(
      mojom::blink::WebDXFeature::kDRAFT_InputCheckboxDefaultIndeterminate));
}

TEST_F(HTMLInputElementTest, DefaultIndeterminateAttributeDisabled) {
  ScopedInputDefaultIndeterminateAttributeForTest scoped_feature(false);
  SetBodyContent("<input id=test type=checkbox defaultindeterminate>");
  EXPECT_FALSE(TestElement().indeterminate());
  EXPECT_FALSE(GetDocument().IsWebDXFeatureCounted(
      mojom::blink::WebDXFeature::kDRAFT_InputCheckboxDefaultIndeterminate));
}

// Removing a disabled <fieldset> notifies its descendants in tree order.
// Removing the checked radio button re-validates the remaining (still
// connected, still fieldset-descendant) radio button of the group while the
// fieldset is already being removed; that must not lose track of the
// fieldset ancestor.
TEST_F(HTMLInputElementTest, RadioGroupInRemovedDisabledFieldset) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <fieldset disabled id=fs>
      <input type=radio name=g id=r1 checked>
      <span><input type=radio name=g id=test required></span>
    </fieldset>
  )HTML");
  HTMLInputElement& r2 = TestElement();
  EXPECT_TRUE(r2.IsDisabledFormControl());
  EXPECT_FALSE(r2.willValidate());
  // Evaluate (and cache) r2's validity, as e.g. accessibility does, so that
  // removing the checked r1 from the group re-validates r2 while the fieldset
  // is being removed.
  EXPECT_TRUE(static_cast<ListedElement&>(r2).IsValidElement());

  Element* fieldset = GetElementById("fs");
  fieldset->remove();

  // Still inside the (now detached) disabled fieldset.
  EXPECT_TRUE(r2.IsDisabledFormControl());
  EXPECT_FALSE(r2.willValidate());
  EXPECT_TRUE(r2.matches(AtomicString(":disabled")));
}

using HTMLInputElementLazyShadowTreeTest = HTMLInputElementTest;

// Inputs inserted and removed again before the next style/layout update are
// unscheduled again; processing the pending list must only create shadow
// trees for inputs that are still scheduled.
TEST_F(HTMLInputElementLazyShadowTreeTest, InsertAndRemoveBeforeUpdate) {
  Document& document = GetDocument();
  Element* body = document.body();
  HeapVector<Member<HTMLInputElement>> inputs;
  // Large enough that a linear search per removal would be noticeable.
  constexpr int kCount = 20000;
  for (int i = 0; i < kCount; ++i) {
    auto* input = MakeGarbageCollected<HTMLInputElement>(document);
    inputs.push_back(input);
    body->AppendChild(input);
    EXPECT_TRUE(input->IsShadowTreeCreationScheduled());
  }
  EXPECT_EQ(document.ScheduledShadowTreeCreationCountForTesting(),
            static_cast<wtf_size_t>(kCount));
  // Remove in insertion (FIFO) order, the worst case for a search from the
  // back of the list.
  for (int i = 0; i < kCount; ++i) {
    inputs[i]->remove();
    EXPECT_FALSE(inputs[i]->IsShadowTreeCreationScheduled());
  }
  EXPECT_EQ(document.ScheduledShadowTreeCreationCountForTesting(), 0u);

  // Re-insert two of them (one twice) and one new input; only those get a
  // shadow tree.
  body->AppendChild(inputs[0]);
  body->AppendChild(inputs[1]);
  inputs[1]->remove();
  body->AppendChild(inputs[1]);
  auto* fresh = MakeGarbageCollected<HTMLInputElement>(document);
  body->AppendChild(fresh);
  EXPECT_TRUE(inputs[0]->IsShadowTreeCreationScheduled());
  EXPECT_TRUE(inputs[1]->IsShadowTreeCreationScheduled());
  EXPECT_FALSE(inputs[2]->IsShadowTreeCreationScheduled());
  EXPECT_EQ(document.ScheduledShadowTreeCreationCountForTesting(), 3u);
  document.UpdateStyleAndLayoutTree();
  EXPECT_EQ(document.ScheduledShadowTreeCreationCountForTesting(), 0u);
  EXPECT_TRUE(inputs[0]->UserAgentShadowRoot());
  EXPECT_TRUE(inputs[1]->UserAgentShadowRoot());
  EXPECT_TRUE(fresh->UserAgentShadowRoot());
  EXPECT_FALSE(inputs[2]->UserAgentShadowRoot());
  EXPECT_FALSE(inputs[0]->IsShadowTreeCreationScheduled());
  EXPECT_FALSE(inputs[1]->IsShadowTreeCreationScheduled());
}

// A document that is not active (no frame; e.g. created by DOMParser) never
// updates style, so inputs inserted into it do not queue lazy shadow tree
// creation there. Moving them into an active document schedules them; moving
// a scheduled input out of the active document unschedules it.
TEST_F(HTMLInputElementLazyShadowTreeTest, InactiveDocument) {
  Document& doc_a = GetDocument();
  ScopedNullExecutionContext execution_context;
  Document* doc_b =
      Document::CreateForTest(execution_context.GetExecutionContext());
  ASSERT_FALSE(doc_b->IsActive());
  doc_b->AppendChild(doc_b->CreateRawElement(html_names::kHTMLTag));
  doc_b->documentElement()->AppendChild(
      doc_b->CreateRawElement(html_names::kBodyTag));
  ASSERT_TRUE(doc_b->body());

  HeapVector<Member<HTMLInputElement>> inputs;
  for (int i = 0; i < 40; ++i) {
    auto* input = MakeGarbageCollected<HTMLInputElement>(*doc_b);
    inputs.push_back(input);
    doc_b->body()->AppendChild(input);
    EXPECT_FALSE(input->IsShadowTreeCreationScheduled());
    EXPECT_FALSE(input->UserAgentShadowRoot());
  }
  EXPECT_EQ(doc_b->ScheduledShadowTreeCreationCountForTesting(), 0u);

  // Tree-order move into the active document.
  for (HTMLInputElement* input : inputs) {
    doc_a.body()->AppendChild(input);
    EXPECT_EQ(&input->GetDocument(), &doc_a);
    EXPECT_TRUE(input->IsShadowTreeCreationScheduled());
  }
  EXPECT_EQ(doc_a.ScheduledShadowTreeCreationCountForTesting(), 40u);
  doc_a.UpdateStyleAndLayoutTree();
  for (HTMLInputElement* input : inputs) {
    EXPECT_FALSE(input->IsShadowTreeCreationScheduled());
    EXPECT_TRUE(input->UserAgentShadowRoot());
  }
  EXPECT_EQ(doc_a.ScheduledShadowTreeCreationCountForTesting(), 0u);

  // A fresh input scheduled in doc_a and moved to doc_b is unscheduled and
  // gets its shadow tree on demand only.
  auto* input = MakeGarbageCollected<HTMLInputElement>(doc_a);
  doc_a.body()->AppendChild(input);
  EXPECT_TRUE(input->IsShadowTreeCreationScheduled());
  doc_b->body()->AppendChild(input);
  EXPECT_EQ(&input->GetDocument(), doc_b);
  EXPECT_FALSE(input->IsShadowTreeCreationScheduled());
  EXPECT_EQ(doc_a.ScheduledShadowTreeCreationCountForTesting(), 0u);
  doc_a.UpdateStyleAndLayoutTree();
  EXPECT_FALSE(input->UserAgentShadowRoot());
  EXPECT_TRUE(input->EnsureShadowSubtree());
}

// Each input remembers only the low bits of its position in the document's
// pending list. With more inputs pending than those bits can distinguish,
// several list slots share the same stored bits, and unscheduling has to find
// the right one; scheduling, unscheduling (in any order) and the flush must
// keep working across that boundary.
TEST_F(HTMLInputElementLazyShadowTreeTest, MorePendingThanIndexBits) {
  Document& document = GetDocument();
  // The inputs only need to occupy slots in the pending list; keep them out
  // of the rendered tree so that the test does not also pay for style and
  // layout of 64k text fields.
  auto* container = MakeGarbageCollected<HTMLDivElement>(document);
  container->SetInlineStyleProperty(CSSPropertyID::kDisplay, CSSValueID::kNone);
  document.body()->AppendChild(container);

  const wtf_size_t range = HTMLInputElement::kShadowTreeCreationIndexHintRange;
  const wtf_size_t count = range + 8;
  HeapVector<Member<HTMLInputElement>> inputs;
  inputs.reserve(count);
  for (wtf_size_t i = 0; i < count; ++i) {
    auto* input = MakeGarbageCollected<HTMLInputElement>(document);
    inputs.push_back(input);
    container->AppendChild(input);
  }
  EXPECT_EQ(document.ScheduledShadowTreeCreationCountForTesting(), count);
  for (wtf_size_t i :
       {wtf_size_t{0}, wtf_size_t{1}, range - 1, range, range + 1, count - 1}) {
    SCOPED_TRACE(i);
    EXPECT_TRUE(inputs[i]->IsShadowTreeCreationScheduled());
    EXPECT_FALSE(inputs[i]->UserAgentShadowRoot());
  }
  // Slots i and i + range store the same bits.
  EXPECT_EQ(inputs[1]->ScheduledShadowTreeCreationIndexHint(),
            inputs[range + 1]->ScheduledShadowTreeCreationIndexHint());

  // Remove the later of two aliasing inputs: the probe has to skip slot 1.
  // The last input is swapped into the freed slot and now aliases slot 1.
  inputs[range + 1]->remove();
  EXPECT_FALSE(inputs[range + 1]->IsShadowTreeCreationScheduled());
  EXPECT_TRUE(inputs[1]->IsShadowTreeCreationScheduled());
  EXPECT_EQ(inputs[count - 1]->ScheduledShadowTreeCreationIndexHint(),
            inputs[1]->ScheduledShadowTreeCreationIndexHint());
  EXPECT_EQ(document.ScheduledShadowTreeCreationCountForTesting(), count - 1);

  // Remove the earlier of two aliasing inputs: found at the first probe. The
  // (new) last input is swapped into slot 0 and now aliases slot `range`.
  inputs[0]->remove();
  EXPECT_FALSE(inputs[0]->IsShadowTreeCreationScheduled());
  EXPECT_TRUE(inputs[range]->IsShadowTreeCreationScheduled());
  EXPECT_TRUE(inputs[count - 2]->IsShadowTreeCreationScheduled());
  EXPECT_EQ(inputs[count - 2]->ScheduledShadowTreeCreationIndexHint(),
            inputs[range]->ScheduledShadowTreeCreationIndexHint());
  EXPECT_EQ(document.ScheduledShadowTreeCreationCountForTesting(), count - 2);

  // The swapped-in inputs and the ones they alias can all still be removed.
  inputs[range]->remove();
  inputs[count - 2]->remove();
  inputs[count - 1]->remove();
  inputs[1]->remove();
  for (wtf_size_t i : {wtf_size_t{1}, range, count - 2, count - 1}) {
    SCOPED_TRACE(i);
    EXPECT_FALSE(inputs[i]->IsShadowTreeCreationScheduled());
  }
  EXPECT_EQ(document.ScheduledShadowTreeCreationCountForTesting(), count - 6);

  // Re-inserting schedules again, at the end of the list.
  container->AppendChild(inputs[0]);
  EXPECT_TRUE(inputs[0]->IsShadowTreeCreationScheduled());
  EXPECT_EQ(document.ScheduledShadowTreeCreationCountForTesting(), count - 5);

  // The flush handles a list longer than the index range, and leaves every
  // element unscheduled.
  document.UpdateStyleAndLayoutTree();
  EXPECT_EQ(document.ScheduledShadowTreeCreationCountForTesting(), 0u);
  for (wtf_size_t i :
       {wtf_size_t{0}, wtf_size_t{2}, range - 1, range + 2, range + 3}) {
    SCOPED_TRACE(i);
    EXPECT_FALSE(inputs[i]->IsShadowTreeCreationScheduled());
    EXPECT_TRUE(inputs[i]->UserAgentShadowRoot());
  }
  // Removed before the flush: never got a shadow tree.
  for (wtf_size_t i : {wtf_size_t{1}, range, range + 1, count - 2, count - 1}) {
    SCOPED_TRACE(i);
    EXPECT_FALSE(inputs[i]->UserAgentShadowRoot());
  }
}

TEST_F(HTMLInputElementTest, PasswordRevealEmptyInsertion) {
  ScopedPasswordRevealForTest scoped_password_reveal(true);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=test type=password style='width: 300px'>");
  UpdateAllLifecyclePhasesForTest();
  HTMLInputElement& input = TestElement();
  input.Focus();

  Element* button = input.UserAgentShadowRoot()->getElementById(
      shadow_element_names::kIdPasswordRevealButton);
  ASSERT_TRUE(button);
  EXPECT_EQ(button->EnsureComputedStyle()->Display(), EDisplay::kNone);

  // Inserting empty text should not reveal the button.
  GetDocument().execCommand("insertText", false, "", ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(button->EnsureComputedStyle()->Display(), EDisplay::kNone);

  // Pressing Alt-F8 should not reveal the password or button because no text
  // was inserted.
  KeyboardEventInit* init = KeyboardEventInit::Create();
  init->setKey("F8");
  init->setAltKey(true);
  auto* event =
      MakeGarbageCollected<KeyboardEvent>(event_type_names::kKeydown, init);
  input.DispatchEvent(*event);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(input.ShouldRevealPassword());
  EXPECT_EQ(button->EnsureComputedStyle()->Display(), EDisplay::kNone);

  // Inserting non-empty text should reveal the button.
  GetDocument().execCommand("insertText", false, "a", ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(button->EnsureComputedStyle()->Display(), EDisplay::kBlock);
}

TEST_F(HTMLInputElementTest, SetValuePreservesSuggestedValueAlias) {
  SetBodyContent("<input id=test type=text value='initial'>");
  UpdateAllLifecyclePhasesForTest();
  HTMLInputElement& input = TestElement();

  input.SetSuggestedValue("suggested_value");
  ASSERT_EQ("suggested_value", input.SuggestedValue());
  // `SuggestedValue()` returns a reference to `suggested_value_`, which
  // `SetValue()` clears before sanitizing and committing the new value.
  input.SetValue(input.SuggestedValue());
  EXPECT_EQ("suggested_value", input.Value());
  EXPECT_TRUE(input.SuggestedValue().IsNull());

  input.SetSuggestedValue("renderer_suggested");
  ASSERT_EQ("renderer_suggested", input.SuggestedValue());
  input.SetValueFromRenderer(input.SuggestedValue());
  EXPECT_EQ("renderer_suggested", input.Value());
  EXPECT_TRUE(input.SuggestedValue().IsNull());
}

TEST_F(HTMLInputElementTest, SensitiveValueFilledLifecycle) {
  SetBodyContent("<form id=f><input id=test type=text value='initial'></form>");
  auto* form = To<HTMLFormElement>(GetElementById("f"));
  HTMLInputElement& input = TestElement();

  EXPECT_FALSE(input.SensitiveValueFilled());

  // Sensitive autofill sets the flag.
  input.SetAutofillValue("4111111111111111", WebAutofillState::kAutofilled,
                         IsSensitiveAutofillValue(true));
  EXPECT_TRUE(input.SensitiveValueFilled());

  // Non-empty setRangeText, SetValue, and SetValueFromRenderer preserve it.
  input.setRangeText("", 0, 0,
                     V8SelectionMode(V8SelectionMode::Enum::kPreserve),
                     ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(input.SensitiveValueFilled());
  input.SetValue("4111 1111 1111 1111");
  EXPECT_TRUE(input.SensitiveValueFilled());
  input.SetValueFromRenderer("4111-1111-1111-1111");
  EXPECT_TRUE(input.SensitiveValueFilled());

  // Cloning propagates SensitiveValueFilled().
  auto& clone = To<HTMLInputElement>(input.CloneWithoutChildren());
  EXPECT_TRUE(clone.SensitiveValueFilled());

  // Clearing to empty via SetValue or SetValueFromRenderer clears the flag.
  input.SetValue("");
  EXPECT_FALSE(input.SensitiveValueFilled());

  input.SetAutofillValue("4111", WebAutofillState::kAutofilled,
                         IsSensitiveAutofillValue(true));
  EXPECT_TRUE(input.SensitiveValueFilled());
  input.SetValueFromRenderer("");
  EXPECT_FALSE(input.SensitiveValueFilled());

  // Form reset clears the flag even when default value is non-empty.
  input.SetAutofillValue("4111", WebAutofillState::kAutofilled,
                         IsSensitiveAutofillValue(true));
  EXPECT_TRUE(input.SensitiveValueFilled());
  form->reset();
  EXPECT_EQ(input.Value(), "initial");
  EXPECT_FALSE(input.SensitiveValueFilled());

  // Non-sensitive autofill clears a previously sensitive value.
  input.SetAutofillValue("4111", WebAutofillState::kAutofilled,
                         IsSensitiveAutofillValue(true));
  EXPECT_TRUE(input.SensitiveValueFilled());
  input.SetAutofillValue("normal", WebAutofillState::kAutofilled,
                         IsSensitiveAutofillValue(false));
  EXPECT_FALSE(input.SensitiveValueFilled());
}

TEST_F(HTMLInputElementTest, SensitiveValueFilledTypeChange) {
  SetBodyContent("<input id=test type=text>");
  HTMLInputElement& input = TestElement();

  input.SetAutofillValue("4111-1111-1111-1111", WebAutofillState::kAutofilled,
                         IsSensitiveAutofillValue(true));
  EXPECT_TRUE(input.SensitiveValueFilled());

  // Type change to submit/hidden preserves both value attribute and flag.
  input.setType(input_type_names::kSubmit);
  EXPECT_EQ(input.FastGetAttribute(html_names::kValueAttr),
            "4111-1111-1111-1111");
  EXPECT_TRUE(input.SensitiveValueFilled());
  input.setType(input_type_names::kHidden);
  EXPECT_EQ(input.Value(), "4111-1111-1111-1111");
  EXPECT_TRUE(input.SensitiveValueFilled());

  // Changing back to text and then to file empties value and clears flag.
  input.setType(input_type_names::kText);
  EXPECT_TRUE(input.SensitiveValueFilled());
  input.setType(input_type_names::kFile);
  EXPECT_FALSE(input.SensitiveValueFilled());
}

TEST_F(HTMLInputElementTest, SensitiveValueFilledSurvivesReformattingHandler) {
  SetBodyContent("<input id=test type=text>");
  HTMLInputElement& input = TestElement();

  class ReformattingListener final : public NativeEventListener {
   public:
    explicit ReformattingListener(HTMLInputElement* input) : input_(input) {}
    void Invoke(ExecutionContext*, Event*) override {
      if (reformatting_) {
        return;
      }
      reformatting_ = true;
      // Temporarily clear and rewrite a formatted value.
      input_->SetValue("");
      input_->SetValue("4111 1111");
      reformatting_ = false;
    }
    void Trace(Visitor* visitor) const override {
      visitor->Trace(input_);
      NativeEventListener::Trace(visitor);
    }

   private:
    Member<HTMLInputElement> input_;
    bool reformatting_ = false;
  };

  input.addEventListener(event_type_names::kInput,
                         MakeGarbageCollected<ReformattingListener>(&input));
  input.SetAutofillValue("41111111", WebAutofillState::kAutofilled,
                         IsSensitiveAutofillValue(true));
  EXPECT_EQ(input.Value(), "4111 1111");
  EXPECT_TRUE(input.SensitiveValueFilled());
}

TEST_F(HTMLInputElementTest, SensitiveValueFilledClearedByEmptyingHandler) {
  SetBodyContent("<input id=test type=text>");
  HTMLInputElement& input = TestElement();

  class ClearingListener final : public NativeEventListener {
   public:
    explicit ClearingListener(HTMLInputElement* input) : input_(input) {}
    void Invoke(ExecutionContext*, Event*) override { input_->SetValue(""); }
    void Trace(Visitor* visitor) const override {
      visitor->Trace(input_);
      NativeEventListener::Trace(visitor);
    }

   private:
    Member<HTMLInputElement> input_;
  };

  input.addEventListener(event_type_names::kInput,
                         MakeGarbageCollected<ClearingListener>(&input));
  input.SetAutofillValue("41111111", WebAutofillState::kAutofilled,
                         IsSensitiveAutofillValue(true));
  EXPECT_EQ(input.Value(), "");
  EXPECT_FALSE(input.SensitiveValueFilled());
}

TEST_F(HTMLInputElementTest, SensitiveValueFilledKillSwitch) {
  ScopedSensitiveValueFilledTrackingForTest scoped_feature(false);
  SetBodyContent("<input id=test type=text>");
  HTMLInputElement& input = TestElement();

  input.SetAutofillValue("41111111", WebAutofillState::kAutofilled,
                         IsSensitiveAutofillValue(true));
  EXPECT_FALSE(input.SensitiveValueFilled());
}

TEST_F(HTMLInputElementTest, TrackSensitiveValueFilledElementRect) {
  ScopedAIPageContentTrackedElementsPasswordForTest scoped_feature(true);
  viz::TrackedElementFeature tracking_feature =
      viz::TrackedElementFeature::kPasswordTracking;

  SetBodyContent("<form id=f><input id=test type=text></form>");
  auto* form = To<HTMLFormElement>(GetElementById("f"));
  HTMLInputElement& input = TestElement();

  EXPECT_FALSE(input.ShouldRedactSensitiveContent());
  EXPECT_FALSE(input.GetTrackedElementSubRect(tracking_feature));

  // Sensitive autofill registers compositor tracking.
  input.SetAutofillValue("4111111111111111", WebAutofillState::kAutofilled,
                         IsSensitiveAutofillValue(true));
  EXPECT_TRUE(input.ShouldRedactSensitiveContent());
  EXPECT_TRUE(input.GetTrackedElementSubRect(tracking_feature));

  // Tracking propagates across cloning.
  auto& clone = To<HTMLInputElement>(input.CloneWithoutChildren());
  EXPECT_TRUE(clone.ShouldRedactSensitiveContent());
  EXPECT_TRUE(clone.GetTrackedElementSubRect(tracking_feature));

  // Tracking survives flipping to type=submit.
  input.setType(input_type_names::kSubmit);
  EXPECT_TRUE(input.ShouldRedactSensitiveContent());
  EXPECT_TRUE(input.GetTrackedElementSubRect(tracking_feature));

  // Clearing to empty stops tracking (including via SetValueFromRenderer).
  input.setType(input_type_names::kText);
  input.SetValueFromRenderer("");
  EXPECT_FALSE(input.ShouldRedactSensitiveContent());
  EXPECT_FALSE(input.GetTrackedElementSubRect(tracking_feature));

  // Form reset stops tracking.
  input.SetAutofillValue("4111", WebAutofillState::kAutofilled,
                         IsSensitiveAutofillValue(true));
  EXPECT_TRUE(input.GetTrackedElementSubRect(tracking_feature));
  form->reset();
  EXPECT_FALSE(input.GetTrackedElementSubRect(tracking_feature));
}

}  // namespace blink

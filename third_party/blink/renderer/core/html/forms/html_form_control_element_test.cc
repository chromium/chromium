// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/forms/html_form_control_element.h"

#include <memory>

#include "base/strings/stringprintf.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/page/scoped_page_pauser.h"
#include "third_party/blink/renderer/core/page/validation_message_client.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/scheduler/public/agent_group_scheduler.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

using mojom::blink::FormControlType;

namespace {
class MockFormValidationMessageClient
    : public GarbageCollected<MockFormValidationMessageClient>,
      public ValidationMessageClient {
 public:
  void ShowValidationMessage(Element& anchor,
                             const String&,
                             TextDirection,
                             const String&,
                             TextDirection) override {
    anchor_ = anchor;
    ++operation_count_;
  }

  void HideValidationMessage(const Element& anchor) override {
    if (anchor_ == &anchor)
      anchor_ = nullptr;
    ++operation_count_;
  }

  bool IsValidationMessageVisible(const Element& anchor) override {
    return anchor_ == &anchor;
  }

  void DocumentDetached(const Document&) override {}
  void DidChangeFocusTo(const Element*) override {}
  void WillBeDestroyed() override {}
  void Trace(Visitor* visitor) const override {
    visitor->Trace(anchor_);
    ValidationMessageClient::Trace(visitor);
  }

  // The number of calls of ShowValidationMessage() and HideValidationMessage().
  int OperationCount() const { return operation_count_; }

 private:
  Member<const Element> anchor_;
  int operation_count_ = 0;
};
}  // namespace

class HTMLFormControlElementTest : public PageTestBase {
 protected:
  void SetUp() override;
};

void HTMLFormControlElementTest::SetUp() {
  PageTestBase::SetUp();
  GetDocument().SetMimeType(AtomicString("text/html"));
}

TEST_F(HTMLFormControlElementTest, customValidationMessageTextDirection) {
  SetHtmlInnerHTML("<body><input pattern='abc' value='def' id=input></body>");

  auto* input = To<HTMLInputElement>(GetElementById("input"));
  input->setCustomValidity(
      String::FromUtf8("\xD8\xB9\xD8\xB1\xD8\xA8\xD9\x89"));
  input->setAttribute(
      html_names::kTitleAttr,
      AtomicString::FromUtf8("\xD8\xB9\xD8\xB1\xD8\xA8\xD9\x89"));

  String message = input->validationMessage().StripWhiteSpace();
  String sub_message = input->ValidationSubMessage().StripWhiteSpace();
  TextDirection message_dir = TextDirection::kRtl;
  TextDirection sub_message_dir = TextDirection::kLtr;

  input->FindCustomValidationMessageTextDirection(message, message_dir,
                                                  sub_message, sub_message_dir);
  EXPECT_EQ(TextDirection::kRtl, message_dir);
  EXPECT_EQ(TextDirection::kLtr, sub_message_dir);

  ComputedStyleBuilder rtl_style_builder(input->GetLayoutObject()->Style());
  rtl_style_builder.SetDirection(TextDirection::kRtl);
  input->GetLayoutObject()->SetStyle(*rtl_style_builder.TakeStyle());
  input->FindCustomValidationMessageTextDirection(message, message_dir,
                                                  sub_message, sub_message_dir);
  EXPECT_EQ(TextDirection::kRtl, message_dir);
  EXPECT_EQ(TextDirection::kLtr, sub_message_dir);

  input->setCustomValidity("Main message.");
  message = input->validationMessage().StripWhiteSpace();
  sub_message = input->ValidationSubMessage().StripWhiteSpace();
  input->FindCustomValidationMessageTextDirection(message, message_dir,
                                                  sub_message, sub_message_dir);
  EXPECT_EQ(TextDirection::kLtr, message_dir);
  EXPECT_EQ(TextDirection::kLtr, sub_message_dir);

  input->setCustomValidity(String());
  message = input->validationMessage().StripWhiteSpace();
  sub_message = input->ValidationSubMessage().StripWhiteSpace();
  input->FindCustomValidationMessageTextDirection(message, message_dir,
                                                  sub_message, sub_message_dir);
  EXPECT_EQ(TextDirection::kLtr, message_dir);
  EXPECT_EQ(TextDirection::kRtl, sub_message_dir);
}

TEST_F(HTMLFormControlElementTest, UpdateValidationMessageSkippedIfPrinting) {
  SetHtmlInnerHTML("<body><input required id=input></body>");
  ValidationMessageClient* validation_message_client =
      MakeGarbageCollected<MockFormValidationMessageClient>();
  GetPage().SetValidationMessageClientForTesting(validation_message_client);
  Page::OrdinaryPages().insert(&GetPage());

  auto* input = To<HTMLInputElement>(GetElementById("input"));
  // print() pauses the page.
  ScopedPagePauser pauser(GetPage().GetAgentGroupScheduler().Isolate());
  input->reportValidity();
  EXPECT_FALSE(validation_message_client->IsValidationMessageVisible(*input));
}

TEST_F(HTMLFormControlElementTest, DoNotUpdateLayoutDuringDOMMutation) {
  // The real ValidationMessageClient has UpdateStyleAndLayout*() in
  // ShowValidationMessage(). So calling it during DOM mutation is
  // dangerous. This test ensures ShowValidationMessage() is NOT called in
  // appendChild(). crbug.com/756408
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<select></select>");
  auto* const select = To<HTMLFormControlElement>(
      GetDocument().QuerySelector(AtomicString("select")));
  auto* const optgroup =
      GetDocument().CreateRawElement(html_names::kOptgroupTag);
  auto* validation_client =
      MakeGarbageCollected<MockFormValidationMessageClient>();
  GetDocument().GetPage()->SetValidationMessageClientForTesting(
      validation_client);

  select->setCustomValidity("foobar");
  select->reportValidity();
  int start_operation_count = validation_client->OperationCount();
  select->appendChild(optgroup);
  EXPECT_EQ(start_operation_count, validation_client->OperationCount())
      << "DOM mutation should not handle validation message UI in it.";
}

class HTMLFormControlElementFormControlTypeTest
    : public HTMLFormControlElementTest,
      public testing::WithParamInterface<
          std::tuple<const char*, const char*, FormControlType>> {
 protected:
  const char* tag_name() const { return std::get<0>(GetParam()); }
  const char* attributes() const { return std::get<1>(GetParam()); }
  FormControlType expected_type() const { return std::get<2>(GetParam()); }
};

TEST_P(HTMLFormControlElementFormControlTypeTest, FormControlType) {
  std::string html =
      base::StringPrintf("<%s %s id=x>", tag_name(), attributes());
  if (tag_name() != std::string_view("input")) {
    html += base::StringPrintf("</%s>", tag_name());
  }
  SCOPED_TRACE(testing::Message() << html);
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      html.c_str());
  auto* form_control = To<HTMLFormControlElement>(GetElementById("x"));
  EXPECT_EQ(form_control->FormControlType(), expected_type())
      << form_control->type().Ascii();
}

INSTANTIATE_TEST_SUITE_P(
    HTMLFormControlElementTest,
    HTMLFormControlElementFormControlTypeTest,
    testing::Values(
        std::make_tuple("button", "", FormControlType::kButtonSubmit),
        std::make_tuple("button",
                        "type=button",
                        FormControlType::kButtonButton),
        std::make_tuple("button",
                        "type=submit",
                        FormControlType::kButtonSubmit),
        std::make_tuple("button", "type=reset", FormControlType::kButtonReset),
        std::make_tuple("fieldset", "", FormControlType::kFieldset),
        std::make_tuple("input", "", FormControlType::kInputText),
        std::make_tuple("input", "type=button", FormControlType::kInputButton),
        std::make_tuple("input",
                        "type=checkbox",
                        FormControlType::kInputCheckbox),
        std::make_tuple("input", "type=color", FormControlType::kInputColor),
        std::make_tuple("input", "type=date", FormControlType::kInputDate),
        // While there is a blink::input_type_names::kDatetime, <input
        // type=datetime> is just a text field.
        std::make_tuple("input", "type=datetime", FormControlType::kInputText),
        std::make_tuple("input",
                        "type=datetime-local",
                        FormControlType::kInputDatetimeLocal),
        std::make_tuple("input", "type=email", FormControlType::kInputEmail),
        std::make_tuple("input", "type=file", FormControlType::kInputFile),
        std::make_tuple("input", "type=hidden", FormControlType::kInputHidden),
        std::make_tuple("input", "type=image", FormControlType::kInputImage),
        std::make_tuple("input", "type=month", FormControlType::kInputMonth),
        std::make_tuple("input", "type=number", FormControlType::kInputNumber),
        std::make_tuple("input",
                        "type=password",
                        FormControlType::kInputPassword),
        std::make_tuple("input", "type=radio", FormControlType::kInputRadio),
        std::make_tuple("input", "type=range", FormControlType::kInputRange),
        std::make_tuple("input", "type=reset", FormControlType::kInputReset),
        std::make_tuple("input", "type=search", FormControlType::kInputSearch),
        std::make_tuple("input", "type=submit", FormControlType::kInputSubmit),
        std::make_tuple("input", "type=tel", FormControlType::kInputTelephone),
        std::make_tuple("input", "type=text", FormControlType::kInputText),
        std::make_tuple("input", "type=time", FormControlType::kInputTime),
        std::make_tuple("input", "type=url", FormControlType::kInputUrl),
        std::make_tuple("input", "type=week", FormControlType::kInputWeek),
        std::make_tuple("output", "", FormControlType::kOutput),
        std::make_tuple("select", "", FormControlType::kSelectOne),
        std::make_tuple("select", "multiple", FormControlType::kSelectMultiple),
        std::make_tuple("textarea", "", FormControlType::kTextArea)));

TEST_F(HTMLFormControlElementTest, IsReadOnly) {
  ScopedFixHTMLFormControlElementIsReadOnlyForTest scoped_feature(
      /*enabled=*/true);

  SetHtmlInnerHTML(
      "<body>"
      "<button id=btn readonly>Click Me</button>"
      "<select id=sel readonly><option>Option</option></select>"
      "<input id=text type=text readonly>"
      "<input id=checkbox type=checkbox readonly>"
      "<textarea id=textarea readonly></textarea>"
      "</body>");

  auto* btn = To<HTMLFormControlElement>(GetElementById("btn"));
  auto* sel = To<HTMLFormControlElement>(GetElementById("sel"));
  auto* text = To<HTMLFormControlElement>(GetElementById("text"));
  auto* checkbox = To<HTMLFormControlElement>(GetElementById("checkbox"));
  auto* textarea = To<HTMLFormControlElement>(GetElementById("textarea"));

  EXPECT_FALSE(btn->IsReadOnly());
  EXPECT_FALSE(sel->IsReadOnly());
  EXPECT_TRUE(text->IsReadOnly());
  EXPECT_FALSE(checkbox->IsReadOnly());
  EXPECT_TRUE(textarea->IsReadOnly());
}

TEST_F(HTMLFormControlElementTest, SupportsRequired) {
  SetHtmlInnerHTML(
      "<body>"
      "<input id=text type=text required>"
      "<input id=file-opt type=file>"
      "<input id=file-req type=file required>"
      "<input id=checkbox type=checkbox>"
      "<input id=radio type=radio>"
      "<input id=date type=date>"
      "<input id=range type=range required>"
      "<input id=color type=color required>"
      "<input id=submit type=submit required>"
      "<input id=btn-input type=button required>"
      "<select id=sel required><option>Option</option></select>"
      "<textarea id=textarea required></textarea>"
      "<button id=btn required>Click Me</button>"
      "<fieldset id=fieldset required></fieldset>"
      "<output id=output required></output>"
      "</body>");

  auto* text = To<HTMLFormControlElement>(GetElementById("text"));
  auto* file_opt = To<HTMLFormControlElement>(GetElementById("file-opt"));
  auto* file_req = To<HTMLFormControlElement>(GetElementById("file-req"));
  auto* checkbox = To<HTMLFormControlElement>(GetElementById("checkbox"));
  auto* radio = To<HTMLFormControlElement>(GetElementById("radio"));
  auto* date = To<HTMLFormControlElement>(GetElementById("date"));
  auto* range = To<HTMLFormControlElement>(GetElementById("range"));
  auto* color = To<HTMLFormControlElement>(GetElementById("color"));
  auto* submit = To<HTMLFormControlElement>(GetElementById("submit"));
  auto* btn_input = To<HTMLFormControlElement>(GetElementById("btn-input"));
  auto* sel = To<HTMLFormControlElement>(GetElementById("sel"));
  auto* textarea = To<HTMLFormControlElement>(GetElementById("textarea"));
  auto* btn = To<HTMLFormControlElement>(GetElementById("btn"));
  auto* fieldset = To<HTMLFormControlElement>(GetElementById("fieldset"));
  auto* output = To<HTMLFormControlElement>(GetElementById("output"));

  EXPECT_TRUE(text->SupportsRequired());
  EXPECT_TRUE(text->IsRequiredFormControl());
  EXPECT_TRUE(file_opt->SupportsRequired());
  EXPECT_FALSE(file_opt->IsRequiredFormControl());
  EXPECT_TRUE(file_req->SupportsRequired());
  EXPECT_TRUE(file_req->IsRequiredFormControl());
  EXPECT_TRUE(checkbox->SupportsRequired());
  EXPECT_TRUE(radio->SupportsRequired());
  EXPECT_TRUE(date->SupportsRequired());
  EXPECT_TRUE(sel->SupportsRequired());
  EXPECT_TRUE(sel->IsRequiredFormControl());
  EXPECT_TRUE(textarea->SupportsRequired());
  EXPECT_TRUE(textarea->IsRequiredFormControl());

  EXPECT_FALSE(range->SupportsRequired());
  EXPECT_FALSE(range->IsRequiredFormControl());
  EXPECT_FALSE(color->SupportsRequired());
  EXPECT_FALSE(color->IsRequiredFormControl());
  EXPECT_FALSE(submit->SupportsRequired());
  EXPECT_FALSE(submit->IsRequiredFormControl());
  EXPECT_FALSE(btn_input->SupportsRequired());
  EXPECT_FALSE(btn_input->IsRequiredFormControl());
  EXPECT_FALSE(btn->SupportsRequired());
  EXPECT_FALSE(btn->IsRequiredFormControl());
  EXPECT_FALSE(fieldset->SupportsRequired());
  EXPECT_FALSE(fieldset->IsRequiredFormControl());
  EXPECT_FALSE(output->SupportsRequired());
  EXPECT_FALSE(output->IsRequiredFormControl());
}

class AutofillTestChromeClient : public EmptyChromeClient {
 public:
  bool IsAutofillableElement(const HTMLFormControlElement& element) override {
    return is_autofillable_;
  }
  void SetIsAutofillable(bool is_autofillable) {
    is_autofillable_ = is_autofillable;
  }

 private:
  bool is_autofillable_ = false;
};

class HTMLFormControlElementAutofillTest : public PageTestBase {
 protected:
  void SetUp() override {
    chrome_client_ = MakeGarbageCollected<AutofillTestChromeClient>();
    SetupPageWithClients(chrome_client_);
    GetDocument().SetMimeType(AtomicString("text/html"));
  }

  Persistent<AutofillTestChromeClient> chrome_client_;
};

TEST_F(HTMLFormControlElementAutofillTest, IsAutofillable) {
  SetHtmlInnerHTML("<body><input id=input></body>");
  auto* input = To<HTMLFormControlElement>(GetElementById("input"));
  ASSERT_NE(input, nullptr);

  chrome_client_->SetIsAutofillable(false);
  EXPECT_FALSE(input->IsAutofillable());

  chrome_client_->SetIsAutofillable(true);
  EXPECT_TRUE(input->IsAutofillable());
}

}  // namespace blink

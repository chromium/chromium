/*
 * Copyright (C) 2012 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/page/chrome_client_impl.h"

#include <optional>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "cc/trees/layer_tree_host.h"
#include "components/autofill/core/common/autofill_features.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom-blink.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/mojom/choosers/color_chooser.mojom-blink.h"
#include "third_party/blink/public/web/web_autofill_client.h"
#include "third_party/blink/public/web/web_autofill_state.h"
#include "third_party/blink/public/web/web_form_related_change_type.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_local_frame_client.h"
#include "third_party/blink/public/web/web_testing_support.h"
#include "third_party/blink/public/web/web_view.h"
#include "third_party/blink/public/web/web_view_client.h"
#include "third_party/blink/renderer/core/dom/dom_implementation.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/editing/commands/typing_command.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/exported/web_view_impl.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/html/forms/color_chooser.h"
#include "third_party/blink/renderer/core/html/forms/color_chooser_client.h"
#include "third_party/blink/renderer/core/html/forms/date_time_chooser.h"
#include "third_party/blink/renderer/core/html/forms/date_time_chooser_client.h"
#include "third_party/blink/renderer/core/html/forms/file_chooser.h"
#include "third_party/blink/renderer/core/html/forms/html_form_element.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/forms/html_text_area_element.h"
#include "third_party/blink/renderer/core/html/forms/mock_file_chooser.h"
#include "third_party/blink/renderer/core/html/forms/text_control_element.h"
#include "third_party/blink/renderer/core/html/html_dialog_element.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/input_type_names.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/loader/frame_load_request.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/scoped_page_pauser.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/language.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"

// To avoid conflicts with the CreateWindow macro from the Windows SDK...
#undef CreateWindow

using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Not;

namespace blink {

namespace {
class FakeChromeClientForAutofill : public EmptyChromeClient {
 public:
  void JavaScriptSetValue(HTMLFormControlElement& element,
                          const String& old_value,
                          bool was_autofilled,
                          bool value_changed) override {
    last_notification_ = {element.GetIdAttribute().Utf8(), old_value.Utf8()};
  }
  std::vector<std::string> GetAndResetLastEvent() {
    return std::exchange(last_notification_, {});
  }

 private:
  std::vector<std::string> last_notification_;
};
}  // namespace

class ViewCreatingClient : public frame_test_helpers::TestWebFrameClient {
 public:
  WebView* CreateNewWindow(
      const WebURLRequest&,
      const WebWindowFeatures&,
      const WebString& name,
      const gfx::Rect& requested_screen_rect,
      WebNavigationPolicy,
      network::mojom::blink::WebSandboxFlags,
      const SessionStorageNamespaceId&,
      bool& consumed_user_gesture,
      const std::optional<WebPictureInPictureWindowOptions>&,
      const WebURL& creator_base_url) override {
    return web_view_helper_.InitializeWithOpener(Frame());
  }

 private:
  frame_test_helpers::WebViewHelper web_view_helper_;
};

class CreateWindowTest : public testing::Test {
 protected:
  void SetUp() override {
    web_view_ = helper_.Initialize(&web_frame_client_);
    main_frame_ = helper_.LocalMainFrame();
    chrome_client_impl_ =
        To<ChromeClientImpl>(&web_view_->GetPage()->GetChromeClient());
  }

  test::TaskEnvironment task_environment_;
  ViewCreatingClient web_frame_client_;
  frame_test_helpers::WebViewHelper helper_;
  raw_ptr<WebViewImpl, UnprotectedInRelease | DanglingUntriaged> web_view_;
  raw_ptr<WebLocalFrame, UnprotectedInRelease | DanglingUntriaged> main_frame_;
  Persistent<ChromeClientImpl> chrome_client_impl_;
};

TEST_F(CreateWindowTest, CreateWindowFromPausedPage) {
  ScopedPagePauser pauser(task_environment_.isolate());
  LocalFrame* frame = To<WebLocalFrameImpl>(main_frame_.get())->GetFrame();
  FrameLoadRequest request(frame->DomWindow(), ResourceRequest());
  request.SetNavigationPolicy(kNavigationPolicyNewForegroundTab);
  WebWindowFeatures features;
  bool consumed_user_gesture = false;
  EXPECT_EQ(nullptr, chrome_client_impl_->CreateWindow(
                         frame, request, g_empty_atom, features,
                         network::mojom::blink::WebSandboxFlags::kNone, "",
                         consumed_user_gesture));
}

class NewWindowUrlCapturingChromeClient : public EmptyChromeClient {
 public:
  NewWindowUrlCapturingChromeClient() = default;

  const KURL& GetLastUrl() { return last_url_; }

 protected:
  Page* CreateWindowDelegate(LocalFrame*,
                             const FrameLoadRequest& frame_load_request,
                             const AtomicString&,
                             const WebWindowFeatures&,
                             network::mojom::blink::WebSandboxFlags,
                             const SessionStorageNamespaceId&,
                             bool& consumed_user_gesture) override {
    LOG(INFO) << "create window delegate called";
    last_url_ = frame_load_request.GetResourceRequest().Url();
    return nullptr;
  }

 private:
  KURL last_url_;
};

class FormSubmissionTest : public PageTestBase {
 public:
  void SubmitForm(HTMLFormElement& form_elem) {
    form_elem.submitFromJavaScript();
  }

 protected:
  void SetUp() override {
    chrome_client_ = MakeGarbageCollected<NewWindowUrlCapturingChromeClient>();
    SetupPageWithClients(chrome_client_,
                         MakeGarbageCollected<SingleChildLocalFrameClient>());
  }

  void SandboxForms() {
    GetFrame().DomWindow()->GetSecurityContext().SetSandboxFlags(
        network::mojom::blink::WebSandboxFlags::kForms);
  }

  Persistent<NewWindowUrlCapturingChromeClient> chrome_client_;
};

class FormSubmissionSandboxTest : public FormSubmissionTest,
                                  public testing::WithParamInterface<bool> {};

class RemoveNodeListener final : public NativeEventListener {
 public:
  explicit RemoveNodeListener(Node* node) : node_(node) {}

  void Invoke(ExecutionContext*, Event*) override { node_->remove(); }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(node_);
    NativeEventListener::Trace(visitor);
  }

 private:
  Member<Node> node_;
};

class MoveNodeListener final : public NativeEventListener {
 public:
  MoveNodeListener(Node* node, Node* new_parent)
      : node_(node), new_parent_(new_parent) {}

  void Invoke(ExecutionContext*, Event*) override {
    new_parent_->appendChild(node_);
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(node_);
    visitor->Trace(new_parent_);
    NativeEventListener::Trace(visitor);
  }

 private:
  Member<Node> node_;
  Member<Node> new_parent_;
};

// form.submit() skips the submit event, but must still honor a sandbox without
// allow-forms before creating the target window. crbug.com/574302196
TEST_P(FormSubmissionSandboxTest, SandboxedSubmitDoesNotCreateWindow) {
  ScopedFormSubmissionSandboxCheckBeforeFormDataForTest scoped_feature(
      GetParam());
  SetHtmlInnerHTML(
      "<form id='form' method='POST' action='https://internal.test/' "
      "target='_blank'>"
      "<input id='input' name='foo' value='bar'>"
      "</form>");
  SandboxForms();
  auto* form = To<HTMLFormElement>(GetElementById("form"));
  auto* input = GetElementById("input");
  form->addEventListener(event_type_names::kFormdata,
                         MakeGarbageCollected<RemoveNodeListener>(input));

  SubmitForm(*form);
  // With the early check disabled, formdata runs before the target safety
  // check.
  EXPECT_EQ(GetParam(), input->isConnected());
  EXPECT_TRUE(chrome_client_->GetLastUrl().IsEmpty());
}

TEST_P(FormSubmissionSandboxTest,
       FormDataListenerAdoptingIntoSandboxDoesNotCreateWindow) {
  ScopedFormSubmissionSandboxCheckBeforeFormDataForTest scoped_feature(
      GetParam());
  SetHtmlInnerHTML(
      "<iframe id='iframe'></iframe>"
      "<form id='form' action='https://internal.test/' target='_blank'>"
      "<input name='foo' value='bar'>"
      "</form>");
  auto* iframe = To<HTMLIFrameElement>(GetElementById("iframe"));
  Document* sandboxed_document = iframe->contentDocument();
  ASSERT_TRUE(sandboxed_document);
  ASSERT_TRUE(sandboxed_document->GetFrame());
  sandboxed_document->domWindow()->GetSecurityContext().SetSandboxFlags(
      network::mojom::blink::WebSandboxFlags::kForms);
  auto* form = To<HTMLFormElement>(GetElementById("form"));
  form->addEventListener(
      event_type_names::kFormdata,
      MakeGarbageCollected<MoveNodeListener>(form, sandboxed_document->body()));

  SubmitForm(*form);
  EXPECT_EQ(sandboxed_document, &form->GetDocument());
  EXPECT_TRUE(form->isConnected());
  EXPECT_TRUE(chrome_client_->GetLastUrl().IsEmpty());
}

TEST_P(FormSubmissionSandboxTest,
       SandboxedDialogSubmissionRespectsFeatureFlag) {
  ScopedFormSubmissionSandboxCheckBeforeFormDataForTest scoped_feature(
      GetParam());
  SetHtmlInnerHTML(
      "<dialog id='dialog' open>"
      "<form id='form' method='dialog'></form>"
      "</dialog>");
  SandboxForms();
  auto* dialog = To<HTMLDialogElement>(GetElementById("dialog"));

  SubmitForm(*To<HTMLFormElement>(GetElementById("form")));
  EXPECT_EQ(GetParam(), dialog->IsOpen());
}

INSTANTIATE_TEST_SUITE_P(All, FormSubmissionSandboxTest, testing::Bool());

TEST_F(FormSubmissionTest, FormDataListenerRemovingFormDoesNotCreateWindow) {
  SetHtmlInnerHTML(
      "<form id='form' action='https://internal.test/' target='_blank'>"
      "<input name='foo' value='bar'>"
      "</form>");
  auto* form = To<HTMLFormElement>(GetElementById("form"));
  form->addEventListener(event_type_names::kFormdata,
                         MakeGarbageCollected<RemoveNodeListener>(form));

  SubmitForm(*form);
  EXPECT_FALSE(form->isConnected());
  EXPECT_TRUE(chrome_client_->GetLastUrl().IsEmpty());
}

TEST_F(FormSubmissionTest, FormDataListenerDetachingFrameDoesNotCrash) {
  SetHtmlInnerHTML("<iframe id='iframe'></iframe>");
  auto* iframe = To<HTMLIFrameElement>(GetElementById("iframe"));
  Document* child_document = iframe->contentDocument();
  ASSERT_TRUE(child_document);
  child_document->body()->SetInnerHTMLWithoutTrustedTypes(
      "<form id='form' action='https://internal.test/' target='_blank'>"
      "<input name='foo' value='bar'>"
      "</form>");
  auto* form =
      To<HTMLFormElement>(child_document->getElementById(AtomicString("form")));
  form->addEventListener(event_type_names::kFormdata,
                         MakeGarbageCollected<RemoveNodeListener>(iframe));

  SubmitForm(*form);
  EXPECT_FALSE(child_document->GetFrame());
  EXPECT_TRUE(chrome_client_->GetLastUrl().IsEmpty());
}

TEST_F(FormSubmissionTest, FormDataListenerMovingFormToOtherDocumentCancels) {
  SetHtmlInnerHTML(
      "<form id='form' action='https://internal.test/' target='_blank'>"
      "<input name='foo' value='bar'>"
      "</form>");
  auto* form = To<HTMLFormElement>(GetElementById("form"));
  Document* other_document =
      GetDocument().implementation().createHTMLDocument();
  ASSERT_FALSE(other_document->GetFrame());
  form->addEventListener(
      event_type_names::kFormdata,
      MakeGarbageCollected<MoveNodeListener>(form, other_document->body()));

  SubmitForm(*form);
  EXPECT_EQ(other_document, &form->GetDocument());
  EXPECT_TRUE(form->isConnected());
  EXPECT_TRUE(chrome_client_->GetLastUrl().IsEmpty());
}

TEST_F(FormSubmissionTest, FormGetSubmissionNewFrameUrlTest) {
  SetHtmlInnerHTML(
      "<!DOCTYPE HTML>"
      "<form id='form' method='GET' action='https://internal.test/' "
      "target='_blank'>"
      "<input name='foo' value='bar'>"
      "</form>");
  auto* form_elem = To<HTMLFormElement>(GetElementById("form"));
  ASSERT_TRUE(form_elem);

  SubmitForm(*form_elem);
  EXPECT_EQ("foo=bar", chrome_client_->GetLastUrl().Query());
}

class FakeColorChooserClient : public GarbageCollected<FakeColorChooserClient>,
                               public ColorChooserClient {
 public:
  FakeColorChooserClient(Element* owner_element)
      : owner_element_(owner_element) {}
  ~FakeColorChooserClient() override = default;

  void Trace(Visitor* visitor) const override {
    visitor->Trace(owner_element_);
    ColorChooserClient::Trace(visitor);
  }

  // ColorChooserClient
  void DidChooseColor(const Color& color) override {}
  void DidEndChooser() override {}
  Element& OwnerElement() const override { return *owner_element_; }
  gfx::Rect ElementRectRelativeToLocalRoot() const override {
    return gfx::Rect();
  }
  Color CurrentColor() override { return Color(); }
  bool ShouldShowAlpha() const override { return false; }
  bool ShouldShowSuggestions() const override { return false; }
  Vector<mojom::blink::ColorSuggestionPtr> Suggestions() const override {
    return Vector<mojom::blink::ColorSuggestionPtr>();
  }

 private:
  Member<Element> owner_element_;
};

class FakeDateTimeChooserClient
    : public GarbageCollected<FakeDateTimeChooserClient>,
      public DateTimeChooserClient {
 public:
  FakeDateTimeChooserClient(Element* owner_element)
      : owner_element_(owner_element) {}
  ~FakeDateTimeChooserClient() override = default;

  void Trace(Visitor* visitor) const override {
    visitor->Trace(owner_element_);
    DateTimeChooserClient::Trace(visitor);
  }

  // DateTimeChooserClient
  Element& OwnerElement() const override { return *owner_element_; }
  void DidChooseValue(const String&) override {}
  void DidChooseValue(double) override {}
  void DidEndChooser() override {}

 private:
  Member<Element> owner_element_;
};

// TODO(crbug.com/779126): A number of popups are not supported in immersive
// mode. The PagePopupSuppressionTests ensure that these unsupported popups
// do not appear in immersive mode.
class PagePopupSuppressionTest : public testing::Test {
 public:
  PagePopupSuppressionTest() = default;

  bool CanOpenColorChooser() {
    LocalFrame* frame = main_frame_->GetFrame();
    Color color;
    ColorChooser* chooser = chrome_client_impl_->OpenColorChooser(
        frame, color_chooser_client_, color);
    if (chooser)
      chooser->EndChooser();
    return !!chooser;
  }

  bool CanOpenDateTimeChooser() {
    LocalFrame* frame = main_frame_->GetFrame();
    DateTimeChooserParameters params;
    params.locale = DefaultLanguage();
    params.type = InputType::Type::kTime;
    DateTimeChooser* chooser = chrome_client_impl_->OpenDateTimeChooser(
        frame, date_time_chooser_client_, params);
    if (chooser)
      chooser->EndChooser();
    return !!chooser;
  }

  Settings* GetSettings() {
    LocalFrame* frame = main_frame_->GetFrame();
    return frame->GetDocument()->GetSettings();
  }

 protected:
  void SetUp() override {
    web_view_ = helper_.Initialize();
    main_frame_ = helper_.LocalMainFrame();
    chrome_client_impl_ =
        To<ChromeClientImpl>(&web_view_->GetPage()->GetChromeClient());
    LocalFrame* frame = helper_.LocalMainFrame()->GetFrame();
    color_chooser_client_ = MakeGarbageCollected<FakeColorChooserClient>(
        frame->GetDocument()->documentElement());
    date_time_chooser_client_ = MakeGarbageCollected<FakeDateTimeChooserClient>(
        frame->GetDocument()->documentElement());
    select_ = MakeGarbageCollected<HTMLSelectElement>(*(frame->GetDocument()));
  }

  void TearDown() override {}

 protected:
  test::TaskEnvironment task_environment_;
  frame_test_helpers::WebViewHelper helper_;
  raw_ptr<WebViewImpl, UnprotectedInRelease | DanglingUntriaged> web_view_;
  Persistent<WebLocalFrameImpl> main_frame_;
  Persistent<ChromeClientImpl> chrome_client_impl_;
  Persistent<FakeColorChooserClient> color_chooser_client_;
  Persistent<FakeDateTimeChooserClient> date_time_chooser_client_;
  Persistent<HTMLSelectElement> select_;
};

// A FileChooserClient which makes FileChooser::OpenFileChooser() success.
class MockFileChooserClient : public GarbageCollected<MockFileChooserClient>,
                              public FileChooserClient {
 public:
  explicit MockFileChooserClient(LocalFrame* frame) : frame_(frame) {}
  void Trace(Visitor* visitor) const override {
    visitor->Trace(frame_);
    FileChooserClient::Trace(visitor);
  }

 private:
  // FilesChosen() and WillOpenPopup() are never called in the test.
  void FilesChosen(FileChooserFileInfoList, const base::FilePath&) override {}
  void WillOpenPopup() override {}
  void FileChooserCanceled() override {}

  LocalFrame* FrameOrNull() const override { return frame_.Get(); }

  Member<LocalFrame> frame_;
};

class FileChooserQueueTest : public testing::Test {
 protected:
  void SetUp() override {
    web_view_ = helper_.Initialize();
    chrome_client_impl_ =
        To<ChromeClientImpl>(&web_view_->GetPage()->GetChromeClient());
  }

  test::TaskEnvironment task_environment_;
  frame_test_helpers::WebViewHelper helper_;
  raw_ptr<WebViewImpl, UnprotectedInRelease | DanglingUntriaged> web_view_;
  Persistent<ChromeClientImpl> chrome_client_impl_;
};

TEST_F(FileChooserQueueTest, DerefQueuedChooser) {
  LocalFrame* frame = helper_.LocalMainFrame()->GetFrame();
  base::RunLoop run_loop_for_chooser1;
  MockFileChooser chooser(frame->GetBrowserInterfaceBroker(),
                          run_loop_for_chooser1.QuitClosure());
  auto* client1 = MakeGarbageCollected<MockFileChooserClient>(frame);
  auto* client2 = MakeGarbageCollected<MockFileChooserClient>(frame);
  mojom::blink::FileChooserParams params;
  params.title = g_empty_string;
  FileChooser* chooser1 = client1->NewFileChooser(params);
  FileChooser* chooser2 = client2->NewFileChooser(params);

  chrome_client_impl_->OpenFileChooser(frame, chooser1);
  chrome_client_impl_->OpenFileChooser(frame, chooser2);
  EXPECT_EQ(2u, chrome_client_impl_->file_chooser_queue_.size());
  chooser2 = nullptr;
  client2 = nullptr;
  ThreadState::Current()->CollectAllGarbageForTesting();

  // Kicks ChromeClientImpl::DidCompleteFileChooser() for chooser1.
  run_loop_for_chooser1.Run();
  chooser.ResponseOnOpenFileChooser(FileChooserFileInfoList());

  EXPECT_EQ(1u, chrome_client_impl_->file_chooser_queue_.size());
  base::RunLoop run_loop_for_chooser2;

  chooser.SetQuitClosure(run_loop_for_chooser2.QuitClosure());
  run_loop_for_chooser2.Run();

  chooser.ResponseOnOpenFileChooser(FileChooserFileInfoList());
}

class AutofillChromeClientTest : public PageTestBase {
 public:
  void SetUp() override {
    chrome_client_ = MakeGarbageCollected<FakeChromeClientForAutofill>();
    SetupPageWithClients(chrome_client_);
    GetFrame().GetSettings()->SetScriptEnabled(true);
  }

  void ExecuteScript(const char* script) {
    ClassicScript::CreateUnspecifiedScript(script)->RunScript(
        GetFrame().DomWindow());
  }

  Persistent<FakeChromeClientForAutofill> chrome_client_;
};

// Validates the JavaScriptChangedValue notification if JavaScript
// overrides the autofilled content of form controls *after* the fill has been
// concluded.
TEST_F(AutofillChromeClientTest, NotificationsOfJavaScriptChangesAfterFill) {
  SetHtmlInnerHTML(R"HTML(
    <!DOCTYPE HTML>
    <form id='form' method='GET' action='https://internal.test/'
        target='_blank'>
      <input id='text'>
      <textarea id='textarea'></textarea>
      <select id='select'>
        <option value='initial' selected>a</option>
        <option value='autofilled_select'>b</option>
        <option value='overridden'>c</option>
      </select>
      <input id='not_autofilled_text'>
    </form>
  )HTML");

  auto* text_element = To<HTMLInputElement>(GetElementById("text"));
  auto* textarea_element = To<HTMLTextAreaElement>(GetElementById("textarea"));
  auto* select_element = To<HTMLSelectElement>(GetElementById("select"));
  auto* not_autofilled_text =
      To<HTMLInputElement>(GetElementById("not_autofilled_text"));

  text_element->SetAutofillValue("autofilled_text");
  textarea_element->SetAutofillValue("autofilled_textarea");
  select_element->SetAutofillValue("autofilled_select",
                                   WebAutofillState::kAutofilled);

  EXPECT_THAT(text_element->Value(), Eq("autofilled_text"));
  EXPECT_THAT(text_element->GetAutofillState(),
              Eq(WebAutofillState::kAutofilled));
  ExecuteScript("document.getElementById('text').value = 'new_text';");
  EXPECT_THAT(text_element->Value(), Eq("new_text"));
  EXPECT_THAT(text_element->GetAutofillState(),
              Eq(WebAutofillState::kNotFilled));
  EXPECT_THAT(chrome_client_->GetAndResetLastEvent(),
              ::testing::ElementsAre("text", "autofilled_text"));

  EXPECT_THAT(textarea_element->Value(), Eq("autofilled_textarea"));
  EXPECT_THAT(textarea_element->GetAutofillState(),
              Eq(WebAutofillState::kAutofilled));
  ExecuteScript("document.getElementById('textarea').value = 'new_text';");
  EXPECT_THAT(textarea_element->Value(), Eq("new_text"));
  EXPECT_THAT(textarea_element->GetAutofillState(),
              Eq(WebAutofillState::kNotFilled));
  EXPECT_THAT(chrome_client_->GetAndResetLastEvent(),
              ::testing::ElementsAre("textarea", "autofilled_textarea"));

  EXPECT_THAT(select_element->Value(), Eq("autofilled_select"));
  EXPECT_THAT(select_element->GetAutofillState(),
              Eq(WebAutofillState::kAutofilled));
  ExecuteScript("document.getElementById('select').value = 'overridden';");
  EXPECT_THAT(select_element->Value(), Eq("overridden"));
  EXPECT_THAT(select_element->GetAutofillState(),
              Eq(WebAutofillState::kNotFilled));
  EXPECT_THAT(chrome_client_->GetAndResetLastEvent(),
              ::testing::ElementsAre("select", "autofilled_select"));

  // Even for elements that are not in state "autofilled", the chrome client is
  // informed about the change.
  EXPECT_THAT(not_autofilled_text->Value().IsNull(), ::testing::IsTrue());
  ExecuteScript(
      "document.getElementById('not_autofilled_text').value = 'new_text';");
  EXPECT_THAT(not_autofilled_text->Value(), Eq("new_text"));
  EXPECT_THAT(chrome_client_->GetAndResetLastEvent(),
              ::testing::ElementsAre("not_autofilled_text", ""));
}

// Validates the JavaScriptChangedValue notification if JavaScript
// overrides the autofilled content of form controls during the fill operation.
// This is the case because a JavaScript event handler on change signals is
// is triggered during the autofill operation.
TEST_F(AutofillChromeClientTest, NotificationsOfJavaScriptChangesDuringFill) {
  SetHtmlInnerHTML(R"HTML(
    <!DOCTYPE HTML>
    <form id='form' method='GET' action='https://internal.test/'
        target='_blank'>
      <input id='text'>
      <textarea id='textarea'></textarea>
      <select id='select'>
        <option value='initial' selected>a</option>
        <option value='autofilled_select'>b</option>
        <option value='overridden'>c</option>
      </select>
    </form>
  )HTML");

  ExecuteScript(R"JS(
    for (const id of ['text', 'textarea', 'select']) {
      document.getElementById(id).addEventListener('change', () => {
        document.getElementById(id).value = 'overridden';
      });
    }
  )JS");

  auto* text_element = To<HTMLInputElement>(GetElementById("text"));
  auto* textarea_element = To<HTMLTextAreaElement>(GetElementById("textarea"));
  auto* select_element = To<HTMLSelectElement>(GetElementById("select"));
  text_element->SetAutofillValue("autofilled_text");
  EXPECT_THAT(text_element->Value(), Eq("overridden"));
  // Note that we expect WebAutofillState::kAutofilled. This is a product
  // decision: Even if the website messes with the content of the field after
  // an autofill, we show it as autofilled. This applies only if the change
  // via JavaScript happens instantaneously during the fill operation, not if
  // JavaScript edits the value later. A common usecase is that we fill a
  // credit card as a sequence of digits and the website inserts spaces to
  // group the digits into blocks of four.
  EXPECT_EQ(text_element->GetAutofillState(), WebAutofillState::kAutofilled);
  EXPECT_THAT(chrome_client_->GetAndResetLastEvent(),
              ::testing::ElementsAre("text", "autofilled_text"));

  textarea_element->SetAutofillValue("autofilled_textarea");
  EXPECT_THAT(textarea_element->Value(), Eq("overridden"));
  EXPECT_EQ(textarea_element->GetAutofillState(),
            WebAutofillState::kAutofilled);
  EXPECT_THAT(chrome_client_->GetAndResetLastEvent(),
              ::testing::ElementsAre("textarea", "autofilled_textarea"));

  select_element->SetAutofillValue("autofilled_select",
                                   WebAutofillState::kAutofilled);
  EXPECT_THAT(select_element->Value(), Eq("overridden"));
  EXPECT_EQ(select_element->GetAutofillState(), WebAutofillState::kAutofilled);
  EXPECT_THAT(chrome_client_->GetAndResetLastEvent(),
              ::testing::ElementsAre("select", "autofilled_select"));
}

class MockWebAutofillClient : public WebAutofillClient {
 public:
  bool IsAutofillableElement(const WebFormControlElement&) const override {
    return is_autofillable_;
  }
  void SetIsAutofillable(bool is_autofillable) {
    is_autofillable_ = is_autofillable;
  }

  void TextFieldValueChanged(const WebFormControlElement& element) override {
    ++text_field_value_changed_count_;
    last_element_ = element;
  }
  int text_field_value_changed_count() const {
    return text_field_value_changed_count_;
  }

  void DidChangeFormRelatedElementDynamically(
      WebFormRelatedChangeType,
      std::optional<mojom::FormControlType> form_control_type,
      base::FunctionRef<WebElement()> element) override {
    last_form_control_type_ = form_control_type;
    last_element_ = element();
  }
  const std::optional<mojom::FormControlType>& last_form_control_type() const {
    return last_form_control_type_;
  }
  const WebElement& last_element() const { return last_element_; }

 private:
  bool is_autofillable_ = false;
  int text_field_value_changed_count_ = 0;
  std::optional<mojom::FormControlType> last_form_control_type_;
  WebElement last_element_;
};

class ChromeClientImplAutofillTest : public testing::Test {
 protected:
  void SetUp() override {
    web_view_ = helper_.Initialize();
    main_frame_ = helper_.LocalMainFrame();
    chrome_client_impl_ =
        To<ChromeClientImpl>(&web_view_->GetPage()->GetChromeClient());
  }

  test::TaskEnvironment task_environment_;
  frame_test_helpers::WebViewHelper helper_;
  raw_ptr<WebViewImpl, UnprotectedInRelease | DanglingUntriaged> web_view_;
  raw_ptr<WebLocalFrame, UnprotectedInRelease | DanglingUntriaged> main_frame_;
  Persistent<ChromeClientImpl> chrome_client_impl_;
};

TEST_F(ChromeClientImplAutofillTest, IsAutofillableElement) {
  frame_test_helpers::LoadHTMLString(
      main_frame_, "<body><input id=input></body>", blink::WebURL());
  auto* web_frame = To<WebLocalFrameImpl>(main_frame_.get());
  MockWebAutofillClient mock_autofill_client;
  web_frame->SetAutofillClient(&mock_autofill_client);

  Document* document = web_frame->GetFrame()->GetDocument();
  auto* input = To<HTMLFormControlElement>(
      document->getElementById(AtomicString("input")));
  ASSERT_NE(input, nullptr);

  mock_autofill_client.SetIsAutofillable(false);
  EXPECT_FALSE(chrome_client_impl_->IsAutofillableElement(*input));

  mock_autofill_client.SetIsAutofillable(true);
  EXPECT_TRUE(chrome_client_impl_->IsAutofillableElement(*input));

  web_frame->SetAutofillClient(nullptr);
}

TEST_F(ChromeClientImplAutofillTest, DidChangeFormRelatedElementDynamically) {
  frame_test_helpers::LoadHTMLString(
      main_frame_,
      "<body><input id=input type=checkbox><form id=form></form>"
      "<input id=password type=password>",
      blink::WebURL());
  auto* web_frame = To<WebLocalFrameImpl>(main_frame_.get());
  MockWebAutofillClient mock_autofill_client;
  web_frame->SetAutofillClient(&mock_autofill_client);

  LocalFrame* frame = web_frame->GetFrame();
  Document* document = frame->GetDocument();
  auto* input =
      To<HTMLElement>(document->getElementById(AtomicString("input")));
  auto* form = To<HTMLElement>(document->getElementById(AtomicString("form")));
  auto* password =
      To<HTMLInputElement>(document->getElementById(AtomicString("password")));

  chrome_client_impl_->DidChangeFormRelatedElementDynamically(
      frame, input, WebFormRelatedChangeType::kAdd);
  EXPECT_EQ(mock_autofill_client.last_form_control_type(),
            mojom::FormControlType::kInputCheckbox);
  EXPECT_EQ(mock_autofill_client.last_element(), WebElement(input));

  chrome_client_impl_->DidChangeFormRelatedElementDynamically(
      frame, form, WebFormRelatedChangeType::kAdd);
  EXPECT_EQ(mock_autofill_client.last_form_control_type(), std::nullopt);
  EXPECT_EQ(mock_autofill_client.last_element(), WebElement(form));

  // The client is told FormControlTypeForAutofill(): a text field that was a
  // password field still counts as one.
  password->setType(input_type_names::kText);
  ASSERT_EQ(password->FormControlType(), mojom::FormControlType::kInputText);
  chrome_client_impl_->DidChangeFormRelatedElementDynamically(
      frame, password, WebFormRelatedChangeType::kAdd);
  EXPECT_EQ(mock_autofill_client.last_form_control_type(),
            mojom::FormControlType::kInputPassword);
  EXPECT_EQ(mock_autofill_client.last_element(), WebElement(password));

  web_frame->SetAutofillClient(nullptr);
}

TEST_F(ChromeClientImplAutofillTest, DidChangeValueInTextField) {
  frame_test_helpers::LoadHTMLString(
      main_frame_,
      "<body><input id=input type=email><textarea id=textarea></textarea>"
      "</body>",
      blink::WebURL());
  auto* web_frame = To<WebLocalFrameImpl>(main_frame_.get());
  MockWebAutofillClient mock_autofill_client;
  web_frame->SetAutofillClient(&mock_autofill_client);

  Document* document = web_frame->GetFrame()->GetDocument();
  auto* input =
      To<HTMLInputElement>(document->getElementById(AtomicString("input")));
  auto* textarea = To<HTMLTextAreaElement>(
      document->getElementById(AtomicString("textarea")));
  ASSERT_NE(input, nullptr);
  ASSERT_NE(textarea, nullptr);

  // Value changes caused by document.execCommand should not notify the
  // autofill client as user text field edits.
  input->Focus();
  ASSERT_TRUE(document->execCommand("insertText", false, "sample@example.com",
                                    ASSERT_NO_EXCEPTION));
  EXPECT_EQ(input->Value(), "sample@example.com");
  EXPECT_EQ(mock_autofill_client.text_field_value_changed_count(), 0);
  EXPECT_TRUE(mock_autofill_client.last_element().IsNull());

  textarea->Focus();
  ASSERT_TRUE(document->execCommand("insertText", false, "sample text",
                                    ASSERT_NO_EXCEPTION));
  EXPECT_EQ(textarea->Value(), "sample text");
  EXPECT_EQ(mock_autofill_client.text_field_value_changed_count(), 0);
  EXPECT_TRUE(mock_autofill_client.last_element().IsNull());

  // User typing outside of document.execCommand notifies the autofill client.
  input->Focus();
  TypingCommand::InsertText(*document, "x", 0,
                            TypingCommand::PasswordEchoBehavior::kDoNotEcho);
  EXPECT_EQ(mock_autofill_client.text_field_value_changed_count(), 1);
  EXPECT_EQ(mock_autofill_client.last_element(), WebElement(input));

  textarea->Focus();
  TypingCommand::InsertText(*document, "y", 0,
                            TypingCommand::PasswordEchoBehavior::kDoNotEcho);
  EXPECT_EQ(mock_autofill_client.text_field_value_changed_count(), 2);
  EXPECT_EQ(mock_autofill_client.last_element(), WebElement(textarea));

  web_frame->SetAutofillClient(nullptr);
}

}  // namespace blink

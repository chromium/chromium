// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/content/renderer/email_verification_handler.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "components/autofill/content/renderer/autofill_agent.h"
#include "components/autofill/content/renderer/autofill_agent_test_api.h"
#include "components/autofill/content/renderer/autofill_renderer_test.h"
#include "components/autofill/content/renderer/form_autofill_util.h"
#include "components/autofill/core/common/autofill_constants.h"
#include "components/autofill/core/common/email_verification_params.h"
#include "content/public/renderer/render_frame.h"
#include "content/public/renderer/render_frame_observer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_registry.h"
#include "third_party/blink/public/platform/web_runtime_features.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_document.h"
#include "third_party/blink/public/web/web_element.h"
#include "third_party/blink/public/web/web_form_control_element.h"
#include "third_party/blink/public/web/web_form_element.h"
#include "third_party/blink/public/web/web_local_frame.h"

namespace autofill {

namespace {

using ::base::test::RunOnceClosure;
using ::testing::_;

// The test below that depends on synchronous script during `SetValue()` uses a
// focused `<input type="time">` token field, whose multiple-fields UI rebuilds
// its shadow subfields (and fires `blur`) when set to a non-time value. Blink
// ships that UI (`InputMultipleFieldsUI`) only on desktop platforms, so the
// test is excluded on Android and iOS.
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
// Runs `on_focus_changed` once when the focused element changes. Used to
// simulate a re-entrant `SendEmailVerificationToken` IPC (as dispatched from a
// nested run loop, e.g. `window.print()`) while `SetValue()` is running.
class FocusChangeObserver : public content::RenderFrameObserver {
 public:
  FocusChangeObserver(content::RenderFrame* render_frame,
                      base::OnceClosure on_focus_changed)
      : content::RenderFrameObserver(render_frame),
        on_focus_changed_(std::move(on_focus_changed)) {}

  void FocusedElementChanged(const blink::WebElement& element) override {
    if (on_focus_changed_) {
      std::move(on_focus_changed_).Run();
    }
  }
  void OnDestruct() override {}

 private:
  base::OnceClosure on_focus_changed_;
};

// Disable both `OmitBlurEventOnElementRemoval` and
// `OmitBlurEventOnUserAgentShadowElementRemoval` in scope so that rebuilding
// `<input type="time">`'s shadow subfields fires synchronous `blur` and
// exercises the re-entrancy path, and restore both defaults (enabled) on
// destruction.
class ScopedSynchronousBlurOnRemoval {
 public:
  ScopedSynchronousBlurOnRemoval() {
    blink::WebRuntimeFeatures::EnableFeatureFromString(
        "OmitBlurEventOnElementRemoval", false);
    blink::WebRuntimeFeatures::EnableFeatureFromString(
        "OmitBlurEventOnUserAgentShadowElementRemoval", false);
  }
  ScopedSynchronousBlurOnRemoval(const ScopedSynchronousBlurOnRemoval&) =
      delete;
  ScopedSynchronousBlurOnRemoval& operator=(
      const ScopedSynchronousBlurOnRemoval&) = delete;
  ~ScopedSynchronousBlurOnRemoval() {
    blink::WebRuntimeFeatures::EnableFeatureFromString(
        "OmitBlurEventOnElementRemoval", true);
    blink::WebRuntimeFeatures::EnableFeatureFromString(
        "OmitBlurEventOnUserAgentShadowElementRemoval", true);
  }
};
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

class EmailVerificationHandlerTest : public test::AutofillRendererTest {
 public:
  EmailVerificationHandlerTest() = default;

  std::optional<EmailVerificationParams> GetEmailVerificationParams(
      std::string_view email_field_id) {
    base::test::TestFuture<const std::optional<EmailVerificationParams>&>
        future;
    autofill_agent().GetEmailVerificationParams(
        form_util::GetFieldRendererId(
            GetFormControlElementById(email_field_id)),
        future.GetCallback());
    return future.Get();
  }
};

// Tests that the verification token is injected into the token field if the
// email field's current value still matches the verified email address.
TEST_F(EmailVerificationHandlerTest,
       EmailVerificationHandlerSharesTokenIfEmailMatches) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTML(R"(<body>
    <form id="form">
      <input type="email" id="email" value="a@example.com">
      <input type="hidden" id="verification" autocomplete="email-verification-token">
    </form>
  </body>)");
  WaitForFormsSeen();

  blink::WebFormElement form_element =
      GetWebElementById("form").DynamicTo<blink::WebFormElement>();
  blink::WebFormControlElement email_element =
      GetFormControlElementById("email");
  blink::WebFormControlElement verification_element =
      GetFormControlElementById("verification");

  EXPECT_CALL(autofill_driver(),
              FormWithEmailVerificationTokenSubmitted(
                  _, form_util::GetFieldRendererId(email_element)));

  autofill_agent().SendEmailVerificationToken(
      form_util::GetFieldRendererId(email_element), "a@example.com",
      "evt_token_123");

  test_api(autofill_agent())
      .email_verification_handler()
      .WillSendSubmitEvent(form_element);

  EXPECT_EQ(verification_element.Value().Utf16(), u"evt_token_123");
}

// Tests that the verification token is NOT injected if the email field's
// current value has changed since verification.
TEST_F(EmailVerificationHandlerTest,
       EmailVerificationHandlerDoesNotShareTokenIfEmailChanges) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTML(R"(<body>
    <form id="form">
      <input type="email" id="email" value="a@example.com">
      <input type="hidden" id="verification" autocomplete="email-verification-token">
    </form>
  </body>)");
  WaitForFormsSeen();

  blink::WebFormElement form_element =
      GetWebElementById("form").DynamicTo<blink::WebFormElement>();
  blink::WebFormControlElement email_element =
      GetFormControlElementById("email");
  blink::WebFormControlElement verification_element =
      GetFormControlElementById("verification");

  EXPECT_CALL(autofill_driver(), FormWithEmailVerificationTokenSubmitted(_, _))
      .Times(0);

  autofill_agent().SendEmailVerificationToken(
      form_util::GetFieldRendererId(email_element), "a@example.com",
      "evt_token_123");

  email_element.SetValue(blink::WebString::FromUtf16(u"b@example.com"));

  test_api(autofill_agent())
      .email_verification_handler()
      .WillSendSubmitEvent(form_element);

  EXPECT_EQ(verification_element.Value().Utf16(), u"");
}

// Tests that the verification token is NOT injected if the email field's
// casing has changed since verification (e.g., user edits casing before
// submit, or page scripts/auto-capitalization alter the input). RPs perform
// byte-for-byte matching of the token's email claim against the submitted form
// email, so mismatched casing would cause verification failure.
TEST_F(EmailVerificationHandlerTest,
       EmailVerificationHandlerDoesNotShareTokenIfEmailCaseChanges) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTML(R"(<body>
    <form id="form">
      <input type="email" id="email" value="a@example.com">
      <input type="hidden" id="verification"
             autocomplete="email-verification-token">
    </form>
  </body>)");
  WaitForFormsSeen();

  blink::WebFormElement form_element =
      GetWebElementById("form").DynamicTo<blink::WebFormElement>();
  blink::WebFormControlElement email_element =
      GetFormControlElementById("email");
  blink::WebFormControlElement verification_element =
      GetFormControlElementById("verification");

  EXPECT_CALL(autofill_driver(), FormWithEmailVerificationTokenSubmitted(_, _))
      .Times(0);

  autofill_agent().SendEmailVerificationToken(
      form_util::GetFieldRendererId(email_element), "a@example.com",
      "evt_token_123");

  email_element.SetValue(blink::WebString::FromUtf16(u"A@example.com"));

  test_api(autofill_agent())
      .email_verification_handler()
      .WillSendSubmitEvent(form_element);

  EXPECT_EQ(verification_element.Value().Utf16(), u"");
}

// Tests that the verification token is NOT injected if the email field has
// been cleared since verification.
TEST_F(EmailVerificationHandlerTest,
       EmailVerificationHandlerDoesNotShareTokenIfEmailIsCleared) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTML(R"(<body>
    <form id="form">
      <input type="email" id="email" value="a@example.com">
      <input type="hidden" id="verification" autocomplete="email-verification-token">
    </form>
  </body>)");
  WaitForFormsSeen();

  blink::WebFormElement form_element =
      GetWebElementById("form").DynamicTo<blink::WebFormElement>();
  blink::WebFormControlElement email_element =
      GetFormControlElementById("email");
  blink::WebFormControlElement verification_element =
      GetFormControlElementById("verification");

  EXPECT_CALL(autofill_driver(), FormWithEmailVerificationTokenSubmitted(_, _))
      .Times(0);

  autofill_agent().SendEmailVerificationToken(
      form_util::GetFieldRendererId(email_element), "a@example.com",
      "evt_token_123");

  email_element.SetValue(blink::WebString::FromUtf16(u""));

  test_api(autofill_agent())
      .email_verification_handler()
      .WillSendSubmitEvent(form_element);

  EXPECT_EQ(verification_element.Value().Utf16(), u"");
}

// Tests that GetEmailVerificationParams correctly queries the nonce from the
// verification token field (including both type="hidden" and boolean hidden
// attribute, with `accepted_algs` omitted when no matching `<meta>` tag is
// present in `<head>`) and ignores non-hidden fields.
TEST_F(EmailVerificationHandlerTest, GetEmailVerificationParams) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTML(R"(<body>
    <form id="form">
      <input type="email" id="email" value="a@example.com">
      <input type="hidden" id="verification" autocomplete="email-verification-token" nonce="test_nonce_123">
    </form>
    <form id="form_hidden_attr">
      <input type="email" id="email_hidden_attr" value="a@example.com">
      <input id="verification_hidden_attr" autocomplete="email-verification-token" nonce="test_nonce_456" hidden>
    </form>
    <form id="form_visible_token">
      <input type="email" id="email_visible" value="a@example.com">
      <input id="verification_visible" autocomplete="email-verification-token" nonce="test_nonce_789">
    </form>
    <form id="form_without_token">
      <input type="email" id="email2" value="b@example.com">
    </form>
  </body>)");
  WaitForFormsSeen();

  blink::WebFormControlElement email_element =
      GetFormControlElementById("email");
  blink::WebFormControlElement email_hidden_attr_element =
      GetFormControlElementById("email_hidden_attr");
  blink::WebFormControlElement email_visible_element =
      GetFormControlElementById("email_visible");
  blink::WebFormControlElement email2_element =
      GetFormControlElementById("email2");

  base::test::TestFuture<const std::optional<EmailVerificationParams>&> future1;
  autofill_agent().GetEmailVerificationParams(
      form_util::GetFieldRendererId(email_element), future1.GetCallback());
  EXPECT_EQ(future1.Get(), EmailVerificationParams("test_nonce_123"));

  base::test::TestFuture<const std::optional<EmailVerificationParams>&>
      future_hidden_attr;
  autofill_agent().GetEmailVerificationParams(
      form_util::GetFieldRendererId(email_hidden_attr_element),
      future_hidden_attr.GetCallback());
  EXPECT_EQ(future_hidden_attr.Get(),
            EmailVerificationParams("test_nonce_456"));

  base::test::TestFuture<const std::optional<EmailVerificationParams>&>
      future_visible;
  autofill_agent().GetEmailVerificationParams(
      form_util::GetFieldRendererId(email_visible_element),
      future_visible.GetCallback());
  EXPECT_EQ(future_visible.Get(), std::nullopt);

  base::test::TestFuture<const std::optional<EmailVerificationParams>&> future2;
  autofill_agent().GetEmailVerificationParams(
      form_util::GetFieldRendererId(email2_element), future2.GetCallback());
  EXPECT_EQ(future2.Get(), std::nullopt);
}

// Tests that GetEmailVerificationParams fails closed when the nonce is longer
// than the Mojo StructTraits allow.
TEST_F(EmailVerificationHandlerTest, GetEmailVerificationParamsOversizedNonce) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTML(base::StrCat({R"(<body>
    <form id="form">
      <input type="email" id="email" value="a@example.com">
      <input type="hidden" id="verification"
             autocomplete="email-verification-token" nonce=")",
                         std::string(kMaxStringLength + 1, 'a'), R"(">
    </form>
  </body>)"}));
  WaitForFormsSeen();

  base::test::TestFuture<const std::optional<EmailVerificationParams>&> future;
  autofill_agent().GetEmailVerificationParams(
      form_util::GetFieldRendererId(GetFormControlElementById("email")),
      future.GetCallback());
  EXPECT_EQ(future.Get(), std::nullopt);
}

// Tests that GetEmailVerificationParams dynamically reads and parses
// `<meta http-equiv="Email-Verification-Accepted-Alg-Values">` elements in
// `<head>` as an RFC 8941 Structured Field List of tokens (distinguishing
// omitted, empty/whitespace/malformed, multiple tags, `<head>` scoping, and
// live DOM mutations).
TEST_F(EmailVerificationHandlerTest, GetEmailVerificationParamsAcceptedAlgs) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTML(R"(
    <head>
      <meta id="algs_meta"
            http-equiv="Email-Verification-Accepted-Alg-Values"
            content="  ML-DSA-44, RS256, ML-DSA-44  ">
    </head>
    <body>
      <form id="form">
        <input type="email" id="email" value="a@example.com">
        <input type="hidden" id="token"
               autocomplete="email-verification-token"
               nonce="nonce_1">
      </form>
    </body>)");
  WaitForFormsSeen();

  // Case-sensitive tokens are deduplicated in document order.
  EXPECT_EQ(GetEmailVerificationParams("email"),
            EmailVerificationParams(
                "nonce_1", std::vector<std::string>{"ML-DSA-44", "RS256"}));

  // When multiple matching `<meta>` tags exist in `<head>` (with
  // case-insensitive `http-equiv`), the last one wins.
  ExecuteJavaScriptForTests(
      "const meta2 = document.createElement('meta');"
      "meta2.setAttribute('http-equiv', "
      "'email-verification-accepted-alg-values');"
      "meta2.setAttribute('content', 'RS256, ES256');"
      "document.head.appendChild(meta2);");
  EXPECT_EQ(GetEmailVerificationParams("email"),
            EmailVerificationParams(
                "nonce_1", std::vector<std::string>{"RS256", "ES256"}));

  // If the last matching `<meta>` tag is malformed, it still wins and fails
  // closed as an empty vector rather than falling back to an earlier tag.
  ExecuteJavaScriptForTests(
      "const meta3 = document.createElement('meta');"
      "meta3.setAttribute('http-equiv', "
      "'Email-Verification-Accepted-Alg-Values');"
      "meta3.setAttribute('content', 'invalid@@syntax');"
      "document.head.appendChild(meta3);");
  EXPECT_EQ(GetEmailVerificationParams("email"),
            EmailVerificationParams("nonce_1", std::vector<std::string>{}));

  // Conversely, a valid `<meta>` tag appended after a malformed one wins.
  ExecuteJavaScriptForTests(
      "const meta4 = document.createElement('meta');"
      "meta4.setAttribute('http-equiv', "
      "'Email-Verification-Accepted-Alg-Values');"
      "meta4.setAttribute('content', 'ML-DSA-87');"
      "document.head.appendChild(meta4);");
  EXPECT_EQ(GetEmailVerificationParams("email"),
            EmailVerificationParams("nonce_1",
                                    std::vector<std::string>{"ML-DSA-87"}));

  // Dynamic mutation of `content` is reflected on the next query.
  ExecuteJavaScriptForTests(
      "document.querySelectorAll('head meta').forEach((m, i) => {"
      "  if (i > 0) m.remove();"
      "});"
      "document.getElementById('algs_meta').setAttribute("
      "'content', 'ML-DSA-65, Ed25519');");
  EXPECT_EQ(GetEmailVerificationParams("email"),
            EmailVerificationParams(
                "nonce_1", std::vector<std::string>{"ML-DSA-65", "Ed25519"}));

  // Empty, whitespace-only, or malformed `content` fails closed as an empty
  // vector (distinct from `std::nullopt`).
  ExecuteJavaScriptForTests(
      "document.getElementById('algs_meta').setAttribute('content', '');");
  EXPECT_EQ(GetEmailVerificationParams("email"),
            EmailVerificationParams("nonce_1", std::vector<std::string>{}));

  ExecuteJavaScriptForTests(
      "document.getElementById('algs_meta').setAttribute('content', '   ');");
  EXPECT_EQ(GetEmailVerificationParams("email"),
            EmailVerificationParams("nonce_1", std::vector<std::string>{}));

  ExecuteJavaScriptForTests(
      "document.getElementById('algs_meta').setAttribute("
      "'content', 'invalid@@syntax');");
  EXPECT_EQ(GetEmailVerificationParams("email"),
            EmailVerificationParams("nonce_1", std::vector<std::string>{}));

  // A `<meta>` without a `content` attribute is ignored (`std::nullopt`).
  ExecuteJavaScriptForTests(
      "document.getElementById('algs_meta').removeAttribute('content');");
  EXPECT_EQ(GetEmailVerificationParams("email"),
            EmailVerificationParams("nonce_1"));

  // Removing the `<head>` `<meta>` restores `std::nullopt`, and a `<meta>`
  // placed inside `<body>` is ignored.
  ExecuteJavaScriptForTests(
      "document.getElementById('algs_meta').remove();"
      "const bodyMeta = document.createElement('meta');"
      "bodyMeta.setAttribute('http-equiv', "
      "'Email-Verification-Accepted-Alg-Values');"
      "bodyMeta.setAttribute('content', 'ML-DSA-44');"
      "document.body.appendChild(bodyMeta);");
  EXPECT_EQ(GetEmailVerificationParams("email"),
            EmailVerificationParams("nonce_1"));
}

// Tests that when a form and its
// `<meta http-equiv="Email-Verification-Accepted-Alg-Values">` tag are declared
// inside an iframe, `GetEmailVerificationParams()` reads the iframe document's
// `<meta>` tag rather than the top-level document's.
TEST_F(EmailVerificationHandlerTest,
       GetEmailVerificationParamsAcceptedAlgsInIframe) {
  LoadHTML(R"(
    <head>
      <meta http-equiv="Email-Verification-Accepted-Alg-Values"
            content="ES256">
    </head>
    <body>
      <iframe id="child" srcdoc='
        <head>
          <meta id="iframe_meta"
                http-equiv="Email-Verification-Accepted-Alg-Values"
                content="ML-DSA-44, RS256">
        </head>
        <body>
          <form>
            <input type="email" id="iframe_email" value="a@example.com">
            <input type="hidden" id="iframe_token"
                   autocomplete="email-verification-token"
                   nonce="iframe_nonce">
          </form>
        </body>'>
      </iframe>
    </body>)");

  blink::WebLocalFrame* child_frame =
      GetMainFrame()->FirstChild()->ToWebLocalFrame();
  ASSERT_TRUE(child_frame);
  content::RenderFrame* child_render_frame =
      content::RenderFrame::FromWebFrame(child_frame);
  ASSERT_TRUE(child_render_frame);

  blink::AssociatedInterfaceRegistry child_registry;
  std::unique_ptr<AutofillAgent> child_autofill_agent = CreateAutofillAgent(
      child_render_frame,
      /*password_autofill_agent=*/nullptr,
      /*password_generation_agent=*/nullptr, &child_registry);

  blink::WebFormControlElement email_element =
      child_frame->GetDocument()
          .GetElementById("iframe_email")
          .DynamicTo<blink::WebFormControlElement>();
  ASSERT_TRUE(email_element);

  auto query_child_params = [&]() {
    base::test::TestFuture<const std::optional<EmailVerificationParams>&>
        future;
    child_autofill_agent->GetEmailVerificationParams(
        form_util::GetFieldRendererId(email_element), future.GetCallback());
    return future.Get();
  };

  // Reads the iframe's own `<meta>` tag rather than the top-level document's.
  EXPECT_EQ(query_child_params(),
            EmailVerificationParams("iframe_nonce", std::vector<std::string>{
                                                        "ML-DSA-44", "RS256"}));

  // Removing the iframe's `<meta>` tag yields `std::nullopt` (does not fall
  // back to the top-level document's `<meta>` tag).
  ExecuteJavaScriptForTests(
      "document.getElementById('child').contentDocument"
      ".getElementById('iframe_meta').remove();");
  EXPECT_EQ(query_child_params(), EmailVerificationParams("iframe_nonce"));

  child_frame->SetAutofillClient(nullptr);
  child_autofill_agent.reset();
}

// Tests that GetEmailVerificationParams returns the token field's nonce even
// if the `nonce` content attribute has been cleared, as Blink does when the
// element is inserted into a document with a header-delivered
// Content-Security-Policy (see `Element::HideNonce()`). `LoadHTML()` cannot
// deliver response headers, so the test clears the attribute directly, which
// mirrors what `Element::HideNonce()` does.
TEST_F(EmailVerificationHandlerTest,
       GetEmailVerificationParamsWithHiddenNonceAttribute) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTML(R"(<body>
    <form id="form">
      <input type="email" id="email" value="a@example.com">
      <input type="hidden" id="verification"
             autocomplete="email-verification-token" nonce="test_nonce_123">
    </form>
  </body>)");
  WaitForFormsSeen();

  blink::WebFormControlElement email_element =
      GetFormControlElementById("email");
  blink::WebFormControlElement verification_element =
      GetFormControlElementById("verification");

  verification_element.SetAttribute("nonce", "");
  ASSERT_EQ(verification_element.GetAttribute("nonce").Utf8(), "");

  base::test::TestFuture<const std::optional<EmailVerificationParams>&> future;
  autofill_agent().GetEmailVerificationParams(
      form_util::GetFieldRendererId(email_element), future.GetCallback());
  EXPECT_EQ(future.Get(), EmailVerificationParams("test_nonce_123"));
}

// Tests that the verification token is injected into an input field using the
// boolean `hidden` attribute instead of type="hidden".
TEST_F(EmailVerificationHandlerTest,
       EmailVerificationHandlerSharesTokenWithHiddenAttributeField) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTML(R"(<body>
    <form id="form">
      <input type="email" id="email" value="a@example.com">
      <input id="verification" autocomplete="email-verification-token" hidden>
    </form>
  </body>)");
  WaitForFormsSeen();

  blink::WebFormElement form_element =
      GetWebElementById("form").DynamicTo<blink::WebFormElement>();
  blink::WebFormControlElement email_element =
      GetFormControlElementById("email");
  blink::WebFormControlElement verification_element =
      GetFormControlElementById("verification");

  EXPECT_CALL(autofill_driver(),
              FormWithEmailVerificationTokenSubmitted(
                  _, form_util::GetFieldRendererId(email_element)));

  autofill_agent().SendEmailVerificationToken(
      form_util::GetFieldRendererId(email_element), "a@example.com",
      "evt_token_456");

  test_api(autofill_agent())
      .email_verification_handler()
      .WillSendSubmitEvent(form_element);

  EXPECT_EQ(verification_element.Value().Utf16(), u"evt_token_456");
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
// Tests that storing additional verification tokens while `SetValue()` fires
// synchronous focus/blur events during `WillSendSubmitEvent()` (which is no
// longer our default behavior) preserves the submitted email field's ID and
// keeps newly stored tokens intact. This is a regression test for b/585341493:
// storing the tokens reallocates the backing store of
// `email_verification_tokens_`, which used to leave a dangling reference that
// was read after `SetValue()`.
TEST_F(EmailVerificationHandlerTest,
       EmailVerificationHandlerSharesTokenWhenMapUpdatesDuringSubmit) {
  std::string html = R"(<body>
    <form id="form0">
      <input type="email" id="email0" value="zero@example.com">
      <input type="hidden" id="token0" autocomplete="email-verification-token">
    </form>
    <form id="form1">
      <input type="email" id="email1" value="one@example.com">
      <input type="time" id="token1" value="12:34:56.789"
             hidden style="display:block"
             autocomplete="email-verification-token">
    </form>)";
  constexpr int kExtraForms = 8;
  for (int i = 2; i < 2 + kExtraForms; ++i) {
    html += base::StringPrintf(
        R"(<form id="form%d">
             <input type="email" id="email%d" value="user%d@example.com">
             <input type="hidden" id="token%d"
                    autocomplete="email-verification-token">
           </form>)",
        i, i, i, i);
  }
  html += "</body>";

  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTML(html.c_str());
  WaitForFormsSeen();

  blink::WebFormElement form0 =
      GetWebElementById("form0").DynamicTo<blink::WebFormElement>();
  blink::WebFormElement form1 =
      GetWebElementById("form1").DynamicTo<blink::WebFormElement>();
  blink::WebFormControlElement email0 = GetFormControlElementById("email0");
  blink::WebFormControlElement email1 = GetFormControlElementById("email1");
  blink::WebFormControlElement token0 = GetFormControlElementById("token0");
  ASSERT_TRUE(form0);
  ASSERT_TRUE(form1);
  ASSERT_TRUE(email0);
  ASSERT_TRUE(email1);
  ASSERT_TRUE(token0);

  const FieldRendererId email0_id = form_util::GetFieldRendererId(email0);
  const FieldRendererId email1_id = form_util::GetFieldRendererId(email1);
  ASSERT_LT(email0_id, email1_id);

  std::vector<FieldRendererId> extra_email_ids;
  for (int i = 2; i < 2 + kExtraForms; ++i) {
    blink::WebFormControlElement extra_email =
        GetFormControlElementById(base::StringPrintf("email%d", i));
    ASSERT_TRUE(extra_email);
    extra_email_ids.push_back(form_util::GetFieldRendererId(extra_email));
  }

  autofill_agent().SendEmailVerificationToken(email1_id, "one@example.com",
                                              "evt_token_1");

  ScopedSynchronousBlurOnRemoval synchronous_blur_behavior;
  GetWebFrameWidget()->SetFocus(true);
  ForceLayoutUpdate();
  ExecuteJavaScriptForTests(R"(
    const token1 = document.getElementById('token1');
    token1.focus();
    token1.removeAttribute('style');
    token1.addEventListener('blur', () => {
      document.body.setAttribute('data-blurred', 'true');
    }, {once: true});
  )");
  ASSERT_FALSE(GetDocument().FocusedElement().IsNull());

  bool tokens_stored_during_submit = false;
  FocusChangeObserver focus_observer(
      GetMainRenderFrame(), base::BindLambdaForTesting([&] {
        tokens_stored_during_submit = true;
        autofill_agent().SendEmailVerificationToken(
            email0_id, "zero@example.com", "evt_token_0");
        for (size_t idx = 0; idx < extra_email_ids.size(); ++idx) {
          autofill_agent().SendEmailVerificationToken(
              extra_email_ids[idx],
              base::StringPrintf("user%zu@example.com", idx + 2),
              "evt_token_extra");
        }
      }));

  base::RunLoop run_loop1;
  EXPECT_CALL(autofill_driver(),
              FormWithEmailVerificationTokenSubmitted(_, email1_id))
      .WillOnce(RunOnceClosure(run_loop1.QuitClosure()));

  test_api(autofill_agent())
      .email_verification_handler()
      .WillSendSubmitEvent(form1);
  run_loop1.Run();

  ASSERT_TRUE(tokens_stored_during_submit);
  EXPECT_EQ(GetDocument().Body().GetAttribute("data-blurred").Utf8(), "true");

  // Verify the newly stored token on `form0` also works normally on submit.
  base::RunLoop run_loop0;
  EXPECT_CALL(autofill_driver(),
              FormWithEmailVerificationTokenSubmitted(_, email0_id))
      .WillOnce(RunOnceClosure(run_loop0.QuitClosure()));
  test_api(autofill_agent())
      .email_verification_handler()
      .WillSendSubmitEvent(form0);
  run_loop0.Run();
  EXPECT_EQ(token0.Value().Utf16(), u"evt_token_0");
}

#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

}  // namespace

}  // namespace autofill

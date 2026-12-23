// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/forms/html_text_area_element.h"

#include <ostream>
#include <utility>
#include <vector>

#include "base/strings/string_util.h"
#include "base/strings/to_string.h"
#include "components/viz/common/surfaces/tracked_element_rects.h"
#include "testing/gmock/include/gmock/gmock-matchers.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_selection_mode.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/html/forms/html_form_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/mock_clipboard_host.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/graphics/color.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/skia/include/core/SkFontTypes.h"

using testing::AllOf;
using testing::Each;
using testing::ElementsAre;
using testing::Field;
using testing::Matcher;
using testing::NotNull;
using testing::SizeIs;

namespace blink {

void PrintTo(const WebFormControlElement::GlyphInfo& info, std::ostream* os) {
  *os << "{glyph: " << info.glyph << ", offset: " << info.offset.ToString()
      << ", tot_adv: " << info.total_advance
      << ", char_index: " << info.character_index << "}";
}

void PrintTo(const WebFormControlElement::TypefaceRunInfo& info,
             std::ostream* os) {
  *os << "\n{glyphs: [\n";
  SkString name;
  info.typeface->getFamilyName(&name);
  for (size_t i = 0; i < info.glyphs.size(); ++i) {
    *os << "  " << testing::PrintToString(info.glyphs[i]);
    if (i + 1 < info.glyphs.size()) {
      *os << ",\n";
    }
  }
  *os << "],\n"
      << "  typeface: " << name.c_str()
      << ",\n  is_horizontal: " << base::ToString(info.is_horizontal)
      << ",\n  is_synthetic_bold: " << base::ToString(info.is_synthetic_bold)
      << ",\n  is_synthetic_italic: "
      << base::ToString(info.is_synthetic_italic) << "\n}";
}

void PrintTo(const WebFormControlElement::TextRunInfo& info, std::ostream* os) {
  *os << "<location: " << info.location.ToString() << ", text: \""
      << info.text.Utf8() << "\",\n";
  for (size_t i = 0; i < info.typeface_runs.size(); ++i) {
    *os << "TypefaceRunInfo #" << i << ":"
        << testing::PrintToString(info.typeface_runs[i]);
    if (i + 1 < info.typeface_runs.size()) {
      *os << "\n";
    }
  }
  *os << ">";
}

namespace {

class TextRunIsMatcher {
 public:
  using is_gtest_matcher = void;

  TextRunIsMatcher(std::vector<std::string> strs, const gfx::RectF& location)
      : TextRunIsMatcher(std::move(strs),
                         location,
                         /*is_synthetic_bold=*/false,
                         /*is_synthetic_italic=*/false) {}

  TextRunIsMatcher(std::vector<std::string> strs,
                   const gfx::RectF& location,
                   bool is_synthetic_bold,
                   bool is_synthetic_italic)
      : strs_(std::move(strs)),
        location_(location),
        is_synthetic_bold_(is_synthetic_bold),
        is_synthetic_italic_(is_synthetic_italic) {}

  bool MatchAndExplain(const WebFormControlElement::TextRunInfo& arg,
                       std::ostream* os) const {
    if (arg.location != location_) {
      if (os) {
        *os << "expected location " << location_.ToString() << " but got "
            << arg.location.ToString();
      }
      return false;
    }

    if (arg.typeface_runs.size() != strs_.size()) {
      if (os) {
        *os << "expected " << strs_.size() << " typeface_runs but got "
            << arg.typeface_runs.size();
      }
      return false;
    }

    size_t typeface_runs_index = 0;
    std::string expected_text;
    size_t expected_character_index = 0;
    for (const std::string& expected_str : strs_) {
      expected_text.append(expected_str);
      const WebFormControlElement::TypefaceRunInfo& run =
          arg.typeface_runs[typeface_runs_index++];

      if (!run.typeface) {
        if (os) {
          *os << "expected a non-null typeface for run #"
              << typeface_runs_index;
        }
        return false;
      }

      if (run.is_synthetic_bold != is_synthetic_bold_) {
        if (os) {
          *os << "expected synthetic bold to be "
              << base::ToString(is_synthetic_bold_) << " for run #"
              << typeface_runs_index;
        }
        return false;
      }
      if (run.is_synthetic_italic != is_synthetic_italic_) {
        if (os) {
          *os << "expected synthetic italic to be "
              << base::ToString(is_synthetic_italic_) << " for run #"
              << typeface_runs_index;
        }
        return false;
      }

      std::vector<SkGlyphID> expected_glyphs(expected_str.size());
      size_t glyph_count = run.typeface->textToGlyphs(
          expected_str.data(), expected_str.size(), SkTextEncoding::kUTF8,
          SkSpan<SkGlyphID>(expected_glyphs));
      expected_glyphs.resize(glyph_count);

      if (run.glyphs.size() != expected_glyphs.size()) {
        if (os) {
          *os << "expected " << expected_glyphs.size() << " glyphs but got "
              << run.glyphs.size();
        }
        return false;
      }

      for (size_t i = 0; i < expected_glyphs.size(); ++i) {
        if (run.glyphs[i].glyph != expected_glyphs[i]) {
          if (os) {
            *os << "glyph at index " << i << " expected " << expected_glyphs[i]
                << " but got " << run.glyphs[i].glyph;
          }
          return false;
        }
        // Assumes that 1 glyph represents 1 UTF-16 Code Unit in the test case
        // data. Otherwise it would be necessary to pass in expected indexes.
        if (run.glyphs[i].character_index != expected_character_index) {
          if (os) {
            *os << "glyph at index " << i << " expected character_index "
                << expected_character_index << " but got "
                << run.glyphs[i].character_index;
          }
          return false;
        }
        ++expected_character_index;
      }
    }

    if (arg.text.Utf8() != expected_text) {
      if (os) {
        *os << "expected text to be \"" << expected_text << "\"  but got \""
            << arg.text.Utf8() << "\"";
      }
      return false;
    }

    return true;
  }

  void DescribeTo(std::ostream* os) const {
    *os << "matches TextRunInfo ";
    DescribeDataTo(os);
  }

  void DescribeNegationTo(std::ostream* os) const {
    *os << "does not match TextRunInfo ";
    DescribeDataTo(os);
  }

 private:
  void DescribeDataTo(std::ostream* os) const {
    *os << "at " << location_.ToString() << " with typeface_runs matching {";
    for (size_t i = 0; i < strs_.size(); ++i) {
      *os << "\"" << strs_[i] << "\"";
      if (i + 1 < strs_.size()) {
        *os << ", ";
      }
    }
    *os << "}";
  }

  const std::vector<std::string> strs_;
  const gfx::RectF location_;
  const bool is_synthetic_bold_;
  const bool is_synthetic_italic_;
};

testing::Matcher<const WebFormControlElement::TextRunInfo&> TextRunIs(
    std::vector<std::string> strs,
    const gfx::RectF& location) {
  return TextRunIsMatcher(std::move(strs), location);
}

testing::Matcher<const WebFormControlElement::TextRunInfo&> TextRunIs(
    std::vector<std::string> strs,
    const gfx::RectF& location,
    bool is_synthetic_bold,
    bool is_synthetic_italic) {
  return TextRunIsMatcher(std::move(strs), location,
                          /*is_synthetic_bold=*/is_synthetic_bold,
                          /*is_synthetic_italic=*/is_synthetic_italic);
}

}  // namespace

class HTMLTextAreaElementTest : public RenderingTest {
 public:
  HTMLTextAreaElementTest() = default;

  void SetUp() override {
    RenderingTest::SetUp();
    clipboard_provider_ =
        std::make_unique<PageTestBase::MockClipboardHostProvider>(
            GetFrame().GetBrowserInterfaceBroker());
  }
  void TearDown() override {
    clipboard_provider_.reset();
    RenderingTest::TearDown();
  }

 protected:
  HTMLTextAreaElement& TestElement() {
    Element* element = GetElementById("test");
    DCHECK(element);
    return To<HTMLTextAreaElement>(*element);
  }

  mojom::blink::ClipboardHost* ClipboardHost() {
    return clipboard_provider_->clipboard_host();
  }

  // Returns the placeholder break element if it's the last child of the inner
  // editor, or nullptr otherwise.
  Element* PlaceholderBreak() {
    Node* last_child = TestElement().InnerEditorElement()->lastChild();
    return TextControlElement::IsPlaceholderBreakElement(last_child)
               ? To<Element>(last_child)
               : nullptr;
  }

  // Returns true if the placeholder break element exists and has aria-hidden.
  bool DoesPlaceholderBreakHaveAriaHidden() {
    Element* placeholder_break = PlaceholderBreak();
    return placeholder_break &&
           placeholder_break->FastHasAttribute(html_names::kAriaHiddenAttr);
  }

  std::unique_ptr<PageTestBase::MockClipboardHostProvider> clipboard_provider_;
};

TEST_F(HTMLTextAreaElementTest, SanitizeUserInputValue) {
  UChar kLeadSurrogate = 0xD800;
  EXPECT_EQ("", HTMLTextAreaElement::SanitizeUserInputValue("", 0));
  EXPECT_EQ("", HTMLTextAreaElement::SanitizeUserInputValue("a", 0));
  EXPECT_EQ("", HTMLTextAreaElement::SanitizeUserInputValue("\n", 0));
  StringBuilder builder;
  builder.Append(kLeadSurrogate);
  String lead_surrogate = builder.ReleaseString();
  EXPECT_EQ("", HTMLTextAreaElement::SanitizeUserInputValue(lead_surrogate, 0));

  EXPECT_EQ("", HTMLTextAreaElement::SanitizeUserInputValue("", 1));
  EXPECT_EQ("", HTMLTextAreaElement::SanitizeUserInputValue(lead_surrogate, 1));
  EXPECT_EQ("a", HTMLTextAreaElement::SanitizeUserInputValue("a", 1));
  EXPECT_EQ("\n", HTMLTextAreaElement::SanitizeUserInputValue("\n", 1));
  EXPECT_EQ("\n", HTMLTextAreaElement::SanitizeUserInputValue("\n", 2));

  EXPECT_EQ("abc", HTMLTextAreaElement::SanitizeUserInputValue(
                       String("abc") + lead_surrogate, 4));
  EXPECT_EQ("a\ncd", HTMLTextAreaElement::SanitizeUserInputValue("a\ncdef", 4));
  EXPECT_EQ("a\rcd", HTMLTextAreaElement::SanitizeUserInputValue("a\rcdef", 4));
  EXPECT_EQ("a\r\ncd",
            HTMLTextAreaElement::SanitizeUserInputValue("a\r\ncdef", 4));
}

TEST_F(HTMLTextAreaElementTest, ValueWithHardLineBreaks) {
  LoadAhem();

  // The textarea can contain four letters in each of lines.
  SetBodyContent(R"HTML(
    <textarea id=test wrap=hard
              style="font:10px Ahem; width:40px; height:200px;"></textarea>
  )HTML");
  HTMLTextAreaElement& textarea = TestElement();
  RunDocumentLifecycle();
  EXPECT_TRUE(textarea.ValueWithHardLineBreaks().empty());

  textarea.SetValue("12345678");
  RunDocumentLifecycle();
  EXPECT_EQ("1234\n5678", textarea.ValueWithHardLineBreaks());

  textarea.SetValue("1234567890\n");
  RunDocumentLifecycle();
  EXPECT_EQ("1234\n5678\n90\n", textarea.ValueWithHardLineBreaks());

  Document& doc = GetDocument();
  auto* inner_editor = textarea.InnerEditorElement();
  inner_editor->setTextContent("");
  // We set the value same as the previous one, but the value consists of four
  // Text nodes.
  inner_editor->appendChild(Text::Create(doc, "12"));
  inner_editor->appendChild(Text::Create(doc, "34"));
  inner_editor->appendChild(Text::Create(doc, "5678"));
  inner_editor->appendChild(Text::Create(doc, "90"));
  inner_editor->appendChild(doc.CreateRawElement(html_names::kBrTag));
  RunDocumentLifecycle();
  EXPECT_EQ("1234\n5678\n90\n", textarea.ValueWithHardLineBreaks());
}

TEST_F(HTMLTextAreaElementTest, ValueWithHardLineBreaksRtl) {
  LoadAhem();

  SetBodyContent(R"HTML(
    <textarea id=test wrap=hard style="font:10px Ahem; width:160px;"></textarea>
  )HTML");
  HTMLTextAreaElement& textarea = TestElement();

#define LTO "\xE2\x80\xAD"
#define RTO "\xE2\x80\xAE"
  textarea.SetValue(
      String::FromUtf8(RTO "Hebrew" LTO " English " RTO "Arabic" LTO));
  // This textarea is rendered as:
  //    -----------------
  //    | EnglishwerbeH |
  //    |cibarA         |
  //     ----------------
  RunDocumentLifecycle();
  EXPECT_EQ(String::FromUtf8(RTO "Hebrew" LTO " English \n" RTO "Arabic" LTO),
            textarea.ValueWithHardLineBreaks());
#undef LTO
#undef RTO
}

TEST_F(HTMLTextAreaElementTest, DefaultToolTip) {
  LoadAhem();

  SetBodyContent(R"HTML(
    <textarea id=test></textarea>
  )HTML");
  HTMLTextAreaElement& textarea = TestElement();

  textarea.SetBooleanAttribute(html_names::kRequiredAttr, true);
  EXPECT_EQ("<<ValidationValueMissing>>", textarea.DefaultToolTip());

  textarea.SetBooleanAttribute(html_names::kNovalidateAttr, true);
  EXPECT_EQ(String(), textarea.DefaultToolTip());

  textarea.removeAttribute(html_names::kNovalidateAttr);
  textarea.SetValue("1234567890\n");
  EXPECT_EQ(String(), textarea.DefaultToolTip());
}

TEST_F(HTMLTextAreaElementTest, DefaultToolTipWithFormNoValidate) {
  LoadAhem();

  SetBodyContent(R"HTML(
    <form novalidate>
      <textarea id=test required></textarea>
    </form>
  )HTML");
  HTMLTextAreaElement& textarea = TestElement();

  EXPECT_EQ(String(), textarea.DefaultToolTip());
}

TEST_F(HTMLTextAreaElementTest, PlaceholderBreakAfterUndo) {
  Document& doc = GetDocument();
  SetBodyContent("<textarea id=test>foo\n</textarea>");
  HTMLTextAreaElement& textarea = TestElement();
  textarea.Focus();

  // Setup for clipboard commands.
  GetFrame().GetSettings()->SetJavaScriptCanAccessClipboard(true);
  GetFrame().GetSettings()->SetDOMPasteAllowed(true);
  GetFrame().SetHadUserInteraction(true);

  // Cut all.
  // Unlike the initial empty value, this leaves the placeholder break element.
  doc.execCommand("selectall", false, "", ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(doc.execCommand("cut", false, "", ASSERT_NO_EXCEPTION));

  // Paste text with the trailing \n.  It removes the placeholder break element.
  ClipboardHost()->WriteText("foo\n");
  ASSERT_TRUE(doc.execCommand("paste", false, "", ASSERT_NO_EXCEPTION));

  // The undo command re-add the placeholder break element.
  doc.execCommand("undo", false, "", ASSERT_NO_EXCEPTION);
  // The test passes if no DCHECK failure.
  GetFrame().SetHadUserInteraction(false);
}

// crbug.com/554925229
TEST_F(HTMLTextAreaElementTest, PlaceholderBreakAriaHiddenAfterPaste) {
  Document& doc = GetDocument();
  SetBodyContent("<textarea id=test></textarea>");
  HTMLTextAreaElement& textarea = TestElement();
  textarea.Focus();
  ASSERT_TRUE(PlaceholderBreak());
  EXPECT_TRUE(DoesPlaceholderBreakHaveAriaHidden());

  GetFrame().GetSettings()->SetJavaScriptCanAccessClipboard(true);
  GetFrame().GetSettings()->SetDOMPasteAllowed(true);
  GetFrame().SetHadUserInteraction(true);

  // The blank last line should be exposed to accessibility.
  ClipboardHost()->WriteText("foo\nbar\n");
  ASSERT_TRUE(doc.execCommand("paste", false, "", ASSERT_NO_EXCEPTION));
  EXPECT_EQ("foo\nbar\n", textarea.Value());
  ASSERT_TRUE(PlaceholderBreak());
  EXPECT_FALSE(DoesPlaceholderBreakHaveAriaHidden());

  // The placeholder break for the empty value should be hidden.
  doc.execCommand("undo", false, "", ASSERT_NO_EXCEPTION);
  EXPECT_EQ("", textarea.Value());
  ASSERT_TRUE(PlaceholderBreak());
  EXPECT_TRUE(DoesPlaceholderBreakHaveAriaHidden());
  GetFrame().SetHadUserInteraction(false);
}

// crbug.com/554925229
TEST_F(HTMLTextAreaElementTest, PlaceholderBreakAriaHiddenAfterLineBreak) {
  Document& doc = GetDocument();
  SetBodyContent("<textarea id=test></textarea>");
  HTMLTextAreaElement& textarea = TestElement();
  textarea.Focus();

  ASSERT_TRUE(
      doc.execCommand("insertLineBreak", false, "", ASSERT_NO_EXCEPTION));
  EXPECT_EQ("\n", textarea.Value());
  ASSERT_TRUE(PlaceholderBreak());
  EXPECT_FALSE(DoesPlaceholderBreakHaveAriaHidden());

  textarea.SetSelectionRange(0, 0);
  ASSERT_TRUE(doc.execCommand("insertText", false, "foo", ASSERT_NO_EXCEPTION));
  EXPECT_EQ("foo\n", textarea.Value());
  ASSERT_TRUE(PlaceholderBreak());
  EXPECT_FALSE(DoesPlaceholderBreakHaveAriaHidden());
}

// crbug.com/554925229
TEST_F(HTMLTextAreaElementTest, PlaceholderBreakAriaHiddenAfterDelete) {
  Document& doc = GetDocument();
  SetBodyContent("<textarea id=test>foo\n</textarea>");
  HTMLTextAreaElement& textarea = TestElement();
  textarea.Focus();
  ASSERT_TRUE(PlaceholderBreak());
  EXPECT_FALSE(DoesPlaceholderBreakHaveAriaHidden());

  // Delete the trailing newline. A remaining placeholder break doesn't
  // represent a line.
  textarea.SetSelectionRange(4, 4);
  ASSERT_TRUE(doc.execCommand("delete", false, "", ASSERT_NO_EXCEPTION));
  EXPECT_EQ("foo", textarea.Value());
  if (PlaceholderBreak()) {
    EXPECT_TRUE(DoesPlaceholderBreakHaveAriaHidden());
  }

  // Delete all.
  textarea.SetSelectionRange(0, 3);
  ASSERT_TRUE(doc.execCommand("delete", false, "", ASSERT_NO_EXCEPTION));
  EXPECT_EQ("", textarea.Value());
  ASSERT_TRUE(PlaceholderBreak());
  EXPECT_TRUE(DoesPlaceholderBreakHaveAriaHidden());
}

// crbug.com/442551790
TEST_F(HTMLTextAreaElementTest, ClearWithInsertText) {
  SetBodyInnerHTML("<textarea id=test>some text\n</textarea>");
  auto& textarea = TestElement();
  textarea.Focus();
  textarea.select();
  const auto* inner_editor =
      To<LayoutBlockFlow>(textarea.GetLayoutBox()->SlowFirstChild());
  ASSERT_TRUE(inner_editor);

  GetDocument().execCommand("insertText", false, "", ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_GT(inner_editor->StitchedSize().height, LayoutUnit());
}

// crbug.com/442600643
TEST_F(HTMLTextAreaElementTest, RemoveLastLineWithInsertText) {
  SetBodyInnerHTML(
      "<textarea id=test style='line-height:20px;'>a\nb</textarea>");
  auto& textarea = TestElement();
  textarea.Focus();
  textarea.SetSelectionRange(2, 3);
  const auto* inner_editor =
      To<LayoutBlockFlow>(textarea.GetLayoutBox()->SlowFirstChild());
  ASSERT_TRUE(inner_editor);

  GetDocument().execCommand("insertText", false, "", ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  // The box should have two lines high.
  EXPECT_EQ(inner_editor->StitchedSize().height, LayoutUnit(20 * 2));
}

TEST_F(HTMLTextAreaElementTest, GetTextInfoFonts) {
  using TypefaceRunInfo = WebFormControlElement::TypefaceRunInfo;

  LoadAhem();
  LoadNoto();

  SetBodyContent(
      "<textarea id=test style='font-family: Ahem, NotoArabic; width:500px'>"
      "XX\n"
      "pp ع\n"
      "</textarea>");
  HTMLTextAreaElement& textarea = TestElement();

  {
    WebFormControlElement::TextInfo text_info = textarea.GetTextInfo();
    EXPECT_GT(text_info.primary_ascent, 0);

    ASSERT_EQ(3u, text_info.text_runs.size());
    ASSERT_EQ(1u, text_info.text_runs[0].typeface_runs.size());
    ASSERT_EQ(1u, text_info.text_runs[1].typeface_runs.size());
    ASSERT_EQ(1u, text_info.text_runs[2].typeface_runs.size());
    TypefaceRunInfo& run1 = text_info.text_runs[0].typeface_runs[0];
    TypefaceRunInfo& run2 = text_info.text_runs[1].typeface_runs[0];
    TypefaceRunInfo& run3 = text_info.text_runs[2].typeface_runs[0];

    ASSERT_TRUE(run1.typeface);
    ASSERT_TRUE(run2.typeface);
    ASSERT_TRUE(run3.typeface);
    EXPECT_EQ(run1.typeface, run2.typeface);
    EXPECT_NE(run1.typeface, run3.typeface);
    ASSERT_EQ(2u, run1.glyphs.size());
    ASSERT_EQ(3u, run2.glyphs.size());
    ASSERT_EQ(1u, run3.glyphs.size());
    const int16_t first_glyph = run1.glyphs[0].glyph;
    EXPECT_EQ(first_glyph, run1.glyphs[1].glyph);
    EXPECT_NE(first_glyph, run2.glyphs[0].glyph);
    EXPECT_NE(first_glyph, run3.glyphs[0].glyph);
    EXPECT_FALSE(run1.is_synthetic_bold);
    EXPECT_FALSE(run1.is_synthetic_italic);
    EXPECT_FALSE(run2.is_synthetic_bold);
    EXPECT_FALSE(run2.is_synthetic_italic);
    EXPECT_FALSE(run3.is_synthetic_bold);
    EXPECT_FALSE(run3.is_synthetic_italic);
  }

  {
    textarea.SetValue(u"Hello, العالم!");
    RunDocumentLifecycle();

    WebFormControlElement::TextInfo text_info = textarea.GetTextInfo();
    ASSERT_EQ(3u, text_info.text_runs.size());

    ASSERT_THAT(
        text_info.text_runs,
        Each(Field(
            &WebFormControlElement::TextRunInfo::typeface_runs,
            AllOf(SizeIs(1),
                  ElementsAre(AllOf(
                      Field(&TypefaceRunInfo::typeface, NotNull()),
                      Field(&TypefaceRunInfo::is_synthetic_bold, false),
                      Field(&TypefaceRunInfo::is_synthetic_italic, false)))))));
    EXPECT_EQ(text_info.text_runs[0].typeface_runs[0].typeface,
              text_info.text_runs[2].typeface_runs[0].typeface);
    EXPECT_NE(text_info.text_runs[0].typeface_runs[0].typeface,
              text_info.text_runs[1].typeface_runs[0].typeface);
    EXPECT_EQ(text_info.text_runs[0].location.y(),
              text_info.text_runs[1].location.y());
    EXPECT_EQ(text_info.text_runs[1].location.y(),
              text_info.text_runs[2].location.y());
  }
}

TEST_F(HTMLTextAreaElementTest, GetTextInfoEmpty) {
  SetBodyContent("<textarea id=test></textarea>");
  HTMLTextAreaElement& textarea = TestElement();

  EXPECT_TRUE(textarea.GetTextInfo().text_runs.empty());
}

TEST_F(HTMLTextAreaElementTest, GetTextInfoSoftWrap) {
  LoadAhem();

  // The textarea can contain four letters in each of lines.
  SetBodyContent(R"HTML(
    <textarea id=test
              style="font:10px Ahem; width:40px; height:200px;"></textarea>
  )HTML");
  HTMLTextAreaElement& textarea = TestElement();
  RunDocumentLifecycle();
  EXPECT_TRUE(textarea.GetTextInfo().text_runs.empty());

  textarea.SetValue("12\n\n345678");
  RunDocumentLifecycle();
  EXPECT_THAT(textarea.GetTextInfo().text_runs,
              ElementsAre(TextRunIs({"12"}, gfx::RectF(0, 0, 20, 10)),
                          TextRunIs({"3456"}, gfx::RectF(0, 20, 40, 10)),
                          TextRunIs({"78"}, gfx::RectF(0, 30, 20, 10))));

  textarea.SetValue("1234567890\n");
  RunDocumentLifecycle();
  EXPECT_THAT(textarea.GetTextInfo().text_runs,
              ElementsAre(TextRunIs({"1234"}, gfx::RectF(0, 0, 40, 10)),
                          TextRunIs({"5678"}, gfx::RectF(0, 10, 40, 10)),
                          TextRunIs({"90"}, gfx::RectF(0, 20, 20, 10))));

  Document& doc = GetDocument();
  auto* inner_editor = textarea.InnerEditorElement();
  inner_editor->setTextContent("");
  // We set the value same as the previous one, but the value consists of four
  // Text nodes.
  inner_editor->appendChild(Text::Create(doc, "12"));
  inner_editor->appendChild(Text::Create(doc, "34"));
  inner_editor->appendChild(Text::Create(doc, "5678"));
  inner_editor->appendChild(Text::Create(doc, "90"));
  inner_editor->appendChild(doc.CreateRawElement(html_names::kBrTag));
  RunDocumentLifecycle();
  EXPECT_THAT(textarea.GetTextInfo().text_runs,
              ElementsAre(TextRunIs({"12"}, gfx::RectF(0, 0, 20, 10)),
                          TextRunIs({"34"}, gfx::RectF(20, 0, 20, 10)),
                          TextRunIs({"5678"}, gfx::RectF(0, 10, 40, 10)),
                          TextRunIs({"90"}, gfx::RectF(0, 20, 20, 10))));
}

TEST_F(HTMLTextAreaElementTest, GetTextInfoLayoutAlign) {
  LoadAhem();

  // The textarea can contain four letters in each of lines.
  SetBodyContent(R"HTML(
    <textarea id=test
              style="font:10px Ahem; width:40px; height:200px; text-align:right;"></textarea> )HTML");
  HTMLTextAreaElement& textarea = TestElement();
  RunDocumentLifecycle();
  EXPECT_TRUE(textarea.GetTextInfo().text_runs.empty());

  textarea.SetValue("12\n\n345678");
  RunDocumentLifecycle();
  EXPECT_THAT(textarea.GetTextInfo().text_runs,
              ElementsAre(TextRunIs({"12"}, gfx::RectF(20, 0, 20, 10)),
                          TextRunIs({"3456"}, gfx::RectF(0, 20, 40, 10)),
                          TextRunIs({"78"}, gfx::RectF(20, 30, 20, 10))));

  textarea.SetValue("1234567890\n");
  RunDocumentLifecycle();
  EXPECT_THAT(textarea.GetTextInfo().text_runs,
              ElementsAre(TextRunIs({"1234"}, gfx::RectF(0, 0, 40, 10)),
                          TextRunIs({"5678"}, gfx::RectF(0, 10, 40, 10)),
                          TextRunIs({"90"}, gfx::RectF(20, 20, 20, 10))));

  Document& doc = GetDocument();
  auto* inner_editor = textarea.InnerEditorElement();
  inner_editor->setTextContent("");
  // We set the value same as the previous one, but the value consists of four
  // Text nodes.
  inner_editor->appendChild(Text::Create(doc, "12"));
  inner_editor->appendChild(Text::Create(doc, "34"));
  inner_editor->appendChild(Text::Create(doc, "5678"));
  inner_editor->appendChild(Text::Create(doc, "90"));
  inner_editor->appendChild(doc.CreateRawElement(html_names::kBrTag));
  RunDocumentLifecycle();
  EXPECT_THAT(textarea.GetTextInfo().text_runs,
              ElementsAre(TextRunIs({"12"}, gfx::RectF(0, 0, 20, 10)),
                          TextRunIs({"34"}, gfx::RectF(20, 0, 20, 10)),
                          TextRunIs({"5678"}, gfx::RectF(0, 10, 40, 10)),
                          TextRunIs({"90"}, gfx::RectF(20, 20, 20, 10))));
}

TEST_F(HTMLTextAreaElementTest, HeuristicCustomPasswordDetectionCSS) {
  SetBodyContent("<textarea id=test>abc</textarea>");
  auto& textarea = TestElement();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(textarea.HasBeenHeuristicCustomPasswordCSS());

  // Applying -webkit-text-security should trigger detection.
  textarea.setAttribute(html_names::kStyleAttr,
                        AtomicString("-webkit-text-security: disc;"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(textarea.HasBeenHeuristicCustomPasswordCSS());
}

TEST_F(HTMLTextAreaElementTest, HeuristicCustomPasswordDetectionJS) {
  SetBodyContent("<textarea id=test></textarea>");
  auto& textarea = TestElement();

  // Programmatic value change.
  textarea.SetValue("****a");
  EXPECT_TRUE(textarea.HasBeenHeuristicCustomPasswordJS());
}

TEST_F(HTMLTextAreaElementTest, HeuristicCustomPasswordDetectionJSBetweenTag) {
  SetBodyContent("<textarea id=test>****a</textarea>");
  auto& textarea = TestElement();

  EXPECT_TRUE(textarea.HasBeenHeuristicCustomPasswordJS());
}

TEST_F(HTMLTextAreaElementTest, CloneKeepsHeuristicCustomPasswordLatches) {
  ScopedAIPageContentTrackedElementsPasswordForTest scoped_feature(true);
  viz::TrackedElementFeature tracking_feature =
      viz::TrackedElementFeature::kPasswordTracking;
  SetBodyContent("<textarea id=test></textarea>");
  auto& textarea = TestElement();
  textarea.SetValue("****a");
  textarea.SetValue("secret");
  ASSERT_TRUE(textarea.HasBeenHeuristicCustomPasswordJS());
  auto& js_clone = To<HTMLTextAreaElement>(textarea.CloneWithoutChildren());
  EXPECT_TRUE(js_clone.HasBeenHeuristicCustomPasswordJS());
  EXPECT_TRUE(js_clone.GetTrackedElementSubRect(tracking_feature));

  SetBodyContent("<textarea id=test>secret</textarea>");
  auto& css_textarea = TestElement();
  css_textarea.setAttribute(html_names::kStyleAttr,
                            AtomicString("-webkit-text-security: disc;"));
  UpdateAllLifecyclePhasesForTest();
  css_textarea.removeAttribute(html_names::kStyleAttr);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(css_textarea.HasBeenHeuristicCustomPasswordCSS());
  auto& css_clone =
      To<HTMLTextAreaElement>(css_textarea.CloneWithoutChildren());
  EXPECT_TRUE(css_clone.HasBeenHeuristicCustomPasswordCSS());
  EXPECT_TRUE(css_clone.GetTrackedElementSubRect(tracking_feature));
}

// crbug.com/506163510
TEST_F(HTMLTextAreaElementTest, AutofillPreviewScrollTopLeak) {
  LoadAhem();
  SetBodyContent(R"HTML(
    <textarea id=test style="width: 100px; height: 30px; letter-spacing: 2000px; overflow: auto;"></textarea>
  )HTML");
  HTMLTextAreaElement& textarea = TestElement();
  RunDocumentLifecycle();

  // Set suggested value (simulate autofill preview)
  textarea.SetSuggestedValue("XXXXXXXXXX");
  RunDocumentLifecycle();

  textarea.setScrollTop(1e9);
  double preview_scroll_top = static_cast<Element&>(textarea).scrollTop();
  textarea.setScrollTop(0);

  // The preview value should NOT leak via scrollTop.
  EXPECT_EQ(preview_scroll_top, 0);

  // Verify it does not scale with length
  textarea.SetSuggestedValue("XXXXXXXXXXXXXXXXXXXX");
  RunDocumentLifecycle();

  textarea.setScrollTop(1e9);
  double preview_scroll_top_2 = static_cast<Element&>(textarea).scrollTop();
  textarea.setScrollTop(0);

  EXPECT_EQ(preview_scroll_top_2, 0);
}

TEST_F(HTMLTextAreaElementTest, AutofillPreviewScrollLeftLeak) {
  LoadAhem();
  SetBodyContent(R"HTML(
    <textarea id=test style="width: 30px; height: 100px; letter-spacing: 2000px; overflow: auto; writing-mode: vertical-lr;"></textarea>
  )HTML");
  HTMLTextAreaElement& textarea = TestElement();
  RunDocumentLifecycle();

  // Set suggested value (simulate autofill preview)
  textarea.SetSuggestedValue("XXXXXXXXXX");
  RunDocumentLifecycle();

  textarea.setScrollLeft(1e9);
  double preview_scroll_left = static_cast<Element&>(textarea).scrollLeft();
  textarea.setScrollLeft(0);

  // The preview value should NOT leak via scrollLeft.
  EXPECT_EQ(preview_scroll_left, 0);

  // Verify it does not scale with length
  textarea.SetSuggestedValue("XXXXXXXXXXXXXXXXXXXX");
  RunDocumentLifecycle();

  textarea.setScrollLeft(1e9);
  double preview_scroll_left_2 = static_cast<Element&>(textarea).scrollLeft();
  textarea.setScrollLeft(0);

  EXPECT_EQ(preview_scroll_left_2, 0);
}

TEST_F(HTMLTextAreaElementTest, AutofillPreviewScrollStateLeak) {
  SetBodyContent(R"HTML(
    <style>
      textarea {
        width: 30px;
        height: 100px;
        letter-spacing: 2000px;
        overflow: auto;
        writing-mode: vertical-lr;
        container-type: scroll-state;
      }
      textarea::before { color: green; }
      @container scroll-state(scrollable) {
        textarea::before { color: lime; }
      }
    </style>
    <textarea id="test"></textarea>
  )HTML");
  HTMLTextAreaElement& textarea = TestElement();
  RunDocumentLifecycle();

  // Set suggested value (simulate autofill preview)
  textarea.SetSuggestedValue("XXXXXXXXXX");
  RunDocumentLifecycle();

  const ComputedStyle* autofill_style =
      textarea.EnsureComputedStyle(kPseudoIdBefore);
  EXPECT_EQ(autofill_style->VisitedDependentColor(GetCSSPropertyColor()),
            Color::FromRGB(0, 128, 0));

  // Scroll-state query should match after replacing autofill preview
  textarea.SetValue("XXXXXXXXXX");
  RunDocumentLifecycle();

  const ComputedStyle* non_autofill_style =
      textarea.EnsureComputedStyle(kPseudoIdBefore);
  EXPECT_EQ(non_autofill_style->VisitedDependentColor(GetCSSPropertyColor()),
            Color::FromRGB(0, 255, 0));
}

TEST_F(HTMLTextAreaElementTest, AutofillPreviewScrollSideChannelsLeak) {
  LoadAhem();
  SetBodyContent(R"HTML(
    <textarea id="test" style="font: 10px Ahem; width: 80px; height: 20px; overflow: auto;"></textarea>
  )HTML");
  HTMLTextAreaElement& textarea = TestElement();
  RunDocumentLifecycle();

  const int baseline_client_width = textarea.clientWidth();
  const int baseline_client_height = textarea.clientHeight();
  const int baseline_offset_height = textarea.OffsetHeight();

  // Set a long suggested value that wraps across many lines and would normally
  // trigger a vertical scrollbar and scrollable overflow.
  textarea.SetSuggestedValue(
      "XXXXXXXXXX XXXXXXXXXX XXXXXXXXXX XXXXXXXXXX XXXXXXXXXX XXXXXXXXXX");
  RunDocumentLifecycle();

  // Neither clientWidth nor clientHeight should shrink due to an auto
  // scrollbar during preview.
  EXPECT_EQ(textarea.clientWidth(), baseline_client_width);
  EXPECT_EQ(textarea.clientHeight(), baseline_client_height);
  EXPECT_EQ(textarea.OffsetHeight(), baseline_offset_height);

  // Programmatic scrolling via setScrollTop / setScrollLeft must not scroll the
  // underlying PaintLayerScrollableArea during preview.
  textarea.setScrollTop(50);
  textarea.setScrollLeft(50);
  RunDocumentLifecycle();

  ASSERT_TRUE(textarea.GetLayoutBox());
  if (const auto* scrollable_area =
          textarea.GetLayoutBox()->GetScrollableArea()) {
    EXPECT_EQ(scrollable_area->GetScrollOffset(), ScrollOffset());
  }
}

TEST_F(HTMLTextAreaElementTest, GetTextInfoSyntheticBoldItalic) {
  LoadAhem();

  SetBodyContent(
      "<textarea id=test style='font:10px Ahem; width:100px; height:100px; "
      "font-weight: bold; font-style: italic;'>"
      "XX"
      "</textarea>");
  HTMLTextAreaElement& textarea = TestElement();

  EXPECT_THAT(textarea.GetTextInfo().text_runs,
              ElementsAre(TextRunIs({"XX"}, gfx::RectF(0, 0, 20, 10),
                                    /*is_synthetic_bold=*/true,
                                    /*is_synthetic_italic=*/true)));
}

TEST_F(HTMLTextAreaElementTest, SensitiveValueFilledLifecycle) {
  SetBodyContent("<form id=f><textarea id=test>initial</textarea></form>");
  auto* form = To<HTMLFormElement>(GetElementById("f"));
  HTMLTextAreaElement& textarea = TestElement();

  EXPECT_FALSE(textarea.SensitiveValueFilled());

  textarea.SetAutofillValue("secret note", WebAutofillState::kAutofilled,
                            IsSensitiveAutofillValue(true));
  EXPECT_TRUE(textarea.SensitiveValueFilled());

  // Non-empty setRangeText and SetValue preserve the flag.
  textarea.setRangeText("", 0, 0,
                        V8SelectionMode(V8SelectionMode::Enum::kPreserve),
                        ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(textarea.SensitiveValueFilled());
  textarea.SetValue("updated secret");
  EXPECT_TRUE(textarea.SensitiveValueFilled());

  // Cloning propagates the flag.
  auto& clone = To<HTMLTextAreaElement>(textarea.CloneWithoutChildren());
  EXPECT_TRUE(clone.SensitiveValueFilled());

  // Clearing to empty clears the flag.
  textarea.SetValue("");
  EXPECT_FALSE(textarea.SensitiveValueFilled());

  // Form reset clears the flag even when default value is non-empty.
  textarea.SetAutofillValue("secret note", WebAutofillState::kAutofilled,
                            IsSensitiveAutofillValue(true));
  EXPECT_TRUE(textarea.SensitiveValueFilled());
  form->reset();
  EXPECT_EQ(textarea.Value(), "initial");
  EXPECT_FALSE(textarea.SensitiveValueFilled());
}

TEST_F(HTMLTextAreaElementTest, TrackSensitiveValueFilledElementRect) {
  ScopedAIPageContentTrackedElementsPasswordForTest scoped_feature(true);
  viz::TrackedElementFeature tracking_feature =
      viz::TrackedElementFeature::kPasswordTracking;

  SetBodyContent("<form id=f><textarea id=test></textarea></form>");
  auto* form = To<HTMLFormElement>(GetElementById("f"));
  HTMLTextAreaElement& textarea = TestElement();

  EXPECT_FALSE(textarea.ShouldRedactSensitiveContent());
  EXPECT_FALSE(textarea.GetTrackedElementSubRect(tracking_feature));

  textarea.SetAutofillValue("secret", WebAutofillState::kAutofilled,
                            IsSensitiveAutofillValue(true));
  EXPECT_TRUE(textarea.ShouldRedactSensitiveContent());
  EXPECT_TRUE(textarea.GetTrackedElementSubRect(tracking_feature));

  auto& clone = To<HTMLTextAreaElement>(textarea.CloneWithoutChildren());
  EXPECT_TRUE(clone.ShouldRedactSensitiveContent());
  EXPECT_TRUE(clone.GetTrackedElementSubRect(tracking_feature));

  textarea.SetValue("");
  EXPECT_FALSE(textarea.GetTrackedElementSubRect(tracking_feature));

  textarea.SetAutofillValue("secret", WebAutofillState::kAutofilled,
                            IsSensitiveAutofillValue(true));
  EXPECT_TRUE(textarea.GetTrackedElementSubRect(tracking_feature));
  form->reset();
  EXPECT_FALSE(textarea.GetTrackedElementSubRect(tracking_feature));
}

}  // namespace blink

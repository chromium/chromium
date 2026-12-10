// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dictation/target.h"

#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "chrome/browser/dictation/callback_target.h"
#include "chrome/browser/dictation/dictation_context_fetcher.h"
#include "chrome/browser/dictation/dom_target.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/editable_level.h"
#include "content/public/browser/focused_node_details.h"
#include "content/public/browser/global_dom_node_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/dom/dom_node_id.h"
#include "third_party/blink/public/mojom/input/focus_type.mojom.h"

namespace dictation {

namespace {

class TestTarget : public DomTarget {
 public:
  explicit TestTarget(const TargetDetails& target_details,
                      bool show_partials = false)
      : DomTarget(target_details, show_partials) {}

  const std::u16string& last_sent_composition() const {
    return last_sent_composition_;
  }
  const gfx::Range& last_sent_composition_replacement_range() const {
    return last_sent_composition_replacement_range_;
  }
  const std::u16string& last_sent_commit() const { return last_sent_commit_; }
  const gfx::Range& last_sent_commit_replacement_range() const {
    return last_sent_commit_replacement_range_;
  }
  const std::u16string& last_sent_paste() const { return last_sent_paste_; }
  int commit_count() const { return commit_count_; }

  void ManuallyCompleteCompositionCallbacks() { auto_run_callbacks_ = false; }

  void RunPendingCallback() {
    ASSERT_TRUE(pending_callback_);
    std::move(pending_callback_).Run();
  }

  // Overrides the composition range reported to the completion callback of the
  // next `SetExternallySourcedComposition` call, to simulate the renderer
  // modifying the composed text (e.g. stripping characters).
  void set_next_composition_range(gfx::Range range) {
    next_composition_range_ = range;
  }

  void set_text_preceding_selection(
      std::optional<std::u16string> text_preceding_selection) {
    text_preceding_selection_ = std::move(text_preceding_selection);
  }

 private:
  void SetExternallySourcedComposition(
      const std::u16string& text,
      const std::vector<ui::ImeTextSpan>& spans,
      const gfx::Range& replacement_range,
      base::OnceCallback<void(const gfx::Range&)> on_complete) override {
    last_sent_composition_ = text;
    last_sent_composition_replacement_range_ = replacement_range;

    uint32_t start =
        replacement_range.IsValid() ? replacement_range.start() : 0;
    gfx::Range resulting_range = next_composition_range_.value_or(
        gfx::Range(start, start + text.length()));
    next_composition_range_.reset();

    SetCompletionCallback(
        on_complete ? base::BindOnce(std::move(on_complete), resulting_range)
                    : base::OnceClosure());
  }

  void CommitExternallySourcedComposition(
      const std::u16string& text,
      const gfx::Range& replacement_range,
      base::OnceClosure on_complete) override {
    last_sent_commit_ = text;
    last_sent_commit_replacement_range_ = replacement_range;
    ++commit_count_;

    SetCompletionCallback(std::move(on_complete));
  }

  void PasteIntoNode(const std::u16string& text) override {
    last_sent_paste_ = text;
  }

  std::optional<std::u16string_view> GetTextPrecedingSelection() override {
    return text_preceding_selection_;
  }

  void SetCompletionCallback(base::OnceClosure on_complete) {
    if (!on_complete) {
      return;
    }

    ASSERT_FALSE(pending_callback_);
    pending_callback_ = std::move(on_complete);
    if (auto_run_callbacks_) {
      RunPendingCallback();
    }
  }

  // Whether the composition completion callbacks are run automatically. Can be
  // set to false to have precise control of ordering.
  bool auto_run_callbacks_ = true;
  base::OnceClosure pending_callback_;

  std::u16string last_sent_composition_;
  gfx::Range last_sent_composition_replacement_range_ =
      gfx::Range::InvalidRange();
  std::u16string last_sent_commit_;
  gfx::Range last_sent_commit_replacement_range_ = gfx::Range::InvalidRange();
  std::u16string last_sent_paste_;
  int commit_count_ = 0;
  std::optional<gfx::Range> next_composition_range_;
  std::optional<std::u16string> text_preceding_selection_;
};

class DictationTargetTest : public ChromeRenderViewHostTestHarness {
 public:
  DictationTargetTest() = default;
  ~DictationTargetTest() override = default;

  content::GlobalDOMNodeId MockTargetInMainFrame(int dom_node_id) {
    return content::GlobalDOMNodeId{main_rfh()->GetWeakDocumentPtr(),
                                    blink::DOMNodeIdType(dom_node_id)};
  }

  content::FocusedNodeDetails MakeFocusChange(int dom_node_id) {
    content::FocusedNodeDetails details;
    details.focus_type = blink::mojom::FocusType::kMouse;
    details.editable_level = content::EditableLevel::kPlaintextEditable;
    details.global_dom_node_id = MockTargetInMainFrame(dom_node_id);
    return details;
  }
};

TEST_F(DictationTargetTest, ComposeThenCommit) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails(target_id, /*richly_editable=*/false));

  EXPECT_EQ(target.last_sent_composition(), u"");
  EXPECT_EQ(target.last_sent_commit(), u"");

  target.SetComposition(u"hello", true);
  EXPECT_EQ(target.last_sent_composition(), u"hello");
  EXPECT_EQ(target.last_sent_commit(), u"");

  target.SetComposition(u"hello world", true);
  EXPECT_EQ(target.last_sent_composition(), u"hello world");
  EXPECT_EQ(target.last_sent_commit(), u"");

  target.CommitComposition(u"hello world", base::NullCallback());
  EXPECT_EQ(target.last_sent_composition(), u"hello world");
  EXPECT_EQ(target.last_sent_commit(), u"hello world");
}

TEST_F(DictationTargetTest, FocusChangeDuringComposition) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails(target_id, /*richly_editable=*/false));

  target.SetComposition(u"A", true);
  EXPECT_EQ(target.last_sent_composition(), u"A");
  EXPECT_EQ(target.last_sent_composition_replacement_range(),
            gfx::Range::InvalidRange());
  EXPECT_EQ(target.last_sent_commit(), u"");

  target.OnFocusChangedInPage(MakeFocusChange(2));

  // Focus was lost, so we don't update the composition.
  target.SetComposition(u"AB", true);
  EXPECT_EQ(target.last_sent_composition(), u"A");
  EXPECT_EQ(target.last_sent_commit(), u"");

  // When we commit, the previous composition would have been committed, so we
  // pass its range as the replacement range.
  target.CommitComposition(u"ABC", base::NullCallback());
  EXPECT_EQ(target.last_sent_composition(), u"A");
  EXPECT_EQ(target.last_sent_commit(), u"ABC");
  EXPECT_EQ(target.last_sent_commit_replacement_range(), gfx::Range(0, 1));
}

TEST_F(DictationTargetTest, FocusChangeDuringCompositionWithRewrite) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails(target_id, /*richly_editable=*/false));

  target.SetComposition(u"A", true);
  EXPECT_EQ(target.last_sent_composition(), u"A");
  EXPECT_EQ(target.last_sent_composition_replacement_range(),
            gfx::Range::InvalidRange());
  EXPECT_EQ(target.last_sent_commit(), u"");

  target.OnFocusChangedInPage(MakeFocusChange(2));

  // Focus was lost, so we don't update the composition.
  target.SetComposition(u"AB", true);
  EXPECT_EQ(target.last_sent_composition(), u"A");
  EXPECT_EQ(target.last_sent_commit(), u"");

  // Even when the committed text rewrites the previously composed prefix, the
  // full rewritten text is committed with the previous composition's range as
  // the replacement range.
  target.CommitComposition(u"XYZ", base::NullCallback());
  EXPECT_EQ(target.last_sent_composition(), u"A");
  EXPECT_EQ(target.last_sent_commit(), u"XYZ");
  EXPECT_EQ(target.last_sent_commit_replacement_range(), gfx::Range(0, 1));
}

TEST_F(DictationTargetTest, FocusChangeBeforeComposition) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails(target_id, /*richly_editable=*/false));

  // If we haven't started composing yet, focus changes don't disrupt our
  // ability to compose later.
  target.OnFocusChangedInPage(MakeFocusChange(2));

  target.SetComposition(u"A", true);
  EXPECT_EQ(target.last_sent_composition(), u"A");
  EXPECT_EQ(target.last_sent_commit(), u"");
}

TEST_F(DictationTargetTest, RichlyEditableNewlinePasteFallback) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails{target_id, /*richly_editable=*/true});

  target.SetComposition(u"hello", true);
  EXPECT_EQ(target.last_sent_composition(), u"hello");
  EXPECT_EQ(target.last_sent_commit(), u"");
  EXPECT_EQ(target.last_sent_paste(), u"");

  target.SetComposition(u"hello\nworld", true);
  // When a newline is encountered, stop composition.
  EXPECT_EQ(target.last_sent_composition(), u"hello");
  EXPECT_EQ(target.last_sent_commit(), u"");
  EXPECT_EQ(target.last_sent_paste(), u"");

  target.SetComposition(u"hello\nworld again", true);
  // Do not compose additional text in the fallback state.
  EXPECT_EQ(target.last_sent_composition(), u"hello");
  EXPECT_EQ(target.last_sent_commit(), u"");
  EXPECT_EQ(target.last_sent_paste(), u"");

  target.CommitComposition(u"hello\nworld again.", base::NullCallback());
  // The entire text should be pasted.
  EXPECT_EQ(target.last_sent_composition(), u"hello");
  EXPECT_EQ(target.last_sent_commit(), u"");
  EXPECT_EQ(target.last_sent_paste(), u"hello\nworld again.");
}

// When the first composition is already multiline, there is no composition to
// cancel. Ensure we don't commit empty text, which would delete any selected
// content as a separate undo step before the paste.
TEST_F(DictationTargetTest,
       RichlyEditableNewlinePasteFallbackWithoutPriorComposition) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails{target_id, /*richly_editable=*/true});

  target.SetComposition(u"hello\nworld", true);
  EXPECT_EQ(target.last_sent_composition(), u"");
  EXPECT_EQ(target.commit_count(), 0);
  EXPECT_EQ(target.last_sent_paste(), u"");

  target.CommitComposition(u"hello\nworld.", base::NullCallback());
  EXPECT_EQ(target.last_sent_composition(), u"");
  EXPECT_EQ(target.commit_count(), 0);
  EXPECT_EQ(target.last_sent_paste(), u"hello\nworld.");
}

TEST_F(DictationTargetTest, RichlyEditableNewlinePasteFallbackWithFocusLoss) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails{target_id, /*richly_editable=*/true});

  target.SetComposition(u"hello", true);
  EXPECT_EQ(target.last_sent_composition(), u"hello");
  EXPECT_EQ(target.last_sent_commit(), u"");
  EXPECT_EQ(target.last_sent_paste(), u"");

  target.SetComposition(u"hello\nworld", true);
  // When a newline is encountered, stop composition.
  EXPECT_EQ(target.last_sent_composition(), u"hello");
  EXPECT_EQ(target.last_sent_commit(), u"");
  EXPECT_EQ(target.last_sent_paste(), u"");

  target.OnFocusChangedInPage(MakeFocusChange(2));

  // As the composition was cleared before the focus change committed anything,
  // the entire text should be pasted.
  target.CommitComposition(u"hello\nworld again.", base::NullCallback());
  EXPECT_EQ(target.last_sent_composition(), u"hello");
  EXPECT_EQ(target.last_sent_commit(), u"");
  EXPECT_EQ(target.last_sent_paste(), u"hello\nworld again.");
}

TEST_F(DictationTargetTest, RichlyEditableFocusLossBeforeNewline) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails{target_id, /*richly_editable=*/true});

  target.SetComposition(u"hello", true);
  EXPECT_EQ(target.last_sent_composition(), u"hello");
  EXPECT_EQ(target.last_sent_commit(), u"");
  EXPECT_EQ(target.last_sent_paste(), u"");

  target.OnFocusChangedInPage(MakeFocusChange(2));

  // As the composition was committed by the focus change, only the remaining
  // text should be pasted.
  target.CommitComposition(u"hello\nworld again.", base::NullCallback());
  EXPECT_EQ(target.last_sent_composition(), u"hello");
  EXPECT_EQ(target.last_sent_commit(), u"");
  EXPECT_EQ(target.last_sent_paste(), u"\nworld again.");
}

TEST_F(DictationTargetTest, NonRichlyEditableNewlineNoPasteFallback) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails{target_id, /*richly_editable=*/false});

  target.SetComposition(u"hello\nworld", true);
  EXPECT_EQ(target.last_sent_composition(), u"hello\nworld");
  EXPECT_EQ(target.last_sent_commit(), u"");
  EXPECT_EQ(target.last_sent_paste(), u"");

  target.CommitComposition(u"hello\nworld", base::NullCallback());
  EXPECT_EQ(target.last_sent_composition(), u"hello\nworld");
  EXPECT_EQ(target.last_sent_commit(), u"hello\nworld");
  EXPECT_EQ(target.last_sent_paste(), u"");
}

TEST_F(DictationTargetTest, AsyncCompositionQueuesMostRecentPartial) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails(target_id, /*richly_editable=*/false),
                    /*show_partials=*/true);
  target.ManuallyCompleteCompositionCallbacks();

  target.SetComposition(u"A", false);
  EXPECT_EQ(target.last_sent_composition(), u"A");

  // Intermediate updates while "A" is in progress.
  target.SetComposition(u"AB", false);
  target.SetComposition(u"ABC", false);
  EXPECT_EQ(target.last_sent_composition(), u"A");

  // "A" completes. Target should skip "AB" and proceed directly to "ABC".
  target.RunPendingCallback();
  EXPECT_EQ(target.last_sent_composition(), u"ABC");

  // "ABC" completes.
  target.RunPendingCallback();
}

TEST_F(DictationTargetTest, PartialCompositionIgnoredWhenShowPartialsFalse) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails(target_id, /*richly_editable=*/false),
                    /*show_partials=*/false);

  target.SetComposition(u"partial", /*is_final=*/false);
  EXPECT_EQ(target.last_sent_composition(), u"");
}

TEST_F(DictationTargetTest, PartialCompositionSentWhenShowPartialsTrue) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails(target_id, /*richly_editable=*/false),
                    /*show_partials=*/true);

  target.SetComposition(u"partial", /*is_final=*/false);
  EXPECT_EQ(target.last_sent_composition(), u"partial");
}

TEST_F(DictationTargetTest, AsyncCompositionQueuesCommit) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails(target_id, /*richly_editable=*/false));
  target.ManuallyCompleteCompositionCallbacks();

  target.SetComposition(u"A", true);
  EXPECT_EQ(target.last_sent_composition(), u"A");

  target.SetComposition(u"AB", true);

  base::test::TestFuture<void> commit_future;
  target.CommitComposition(u"ABC", commit_future.GetCallback());
  EXPECT_EQ(target.last_sent_commit(), u"");
  EXPECT_FALSE(commit_future.IsReady());

  // "A" completes. Target should proceed directly to the commit.
  target.RunPendingCallback();
  EXPECT_EQ(target.last_sent_commit(), u"ABC");
  EXPECT_FALSE(commit_future.IsReady());

  // Commit completes.
  target.RunPendingCallback();
  EXPECT_TRUE(commit_future.Wait());
}

TEST_F(DictationTargetTest, FocusChangeDuringInFlightComposition) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails(target_id, /*richly_editable=*/false));
  target.ManuallyCompleteCompositionCallbacks();

  target.SetComposition(u"hello", true);
  EXPECT_EQ(target.last_sent_composition(), u"hello");

  target.CommitComposition(u"hello world", base::NullCallback());
  EXPECT_EQ(target.last_sent_commit(), u"");

  // Focus changes while "hello" is in progress.
  target.OnFocusChangedInPage(MakeFocusChange(2));

  // "hello" completes. Target proceeds to commit the text, replacing the
  // range of "hello".
  target.RunPendingCallback();
  EXPECT_EQ(target.last_sent_commit(), u"hello world");
  EXPECT_EQ(target.last_sent_commit_replacement_range(), gfx::Range(0, 5));

  target.RunPendingCallback();
}

TEST_F(DictationTargetTest, ModifiedCompositionRangeUsedAsReplacementRange) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails(target_id, /*richly_editable=*/false),
                    /*show_partials=*/true);

  // Simulate the page stripping '?' from "1?", resulting in range [0, 1].
  target.set_next_composition_range(gfx::Range(0, 1));
  target.SetComposition(u"1?", false);
  EXPECT_EQ(target.last_sent_composition(), u"1?");
  EXPECT_EQ(target.last_sent_composition_replacement_range(),
            gfx::Range::InvalidRange());

  // The next composition should pass [0, 1] as the replacement range.
  // Simulate the page stripping '?' and '!' from "1?2!", resulting in [0, 2].
  target.set_next_composition_range(gfx::Range(0, 2));
  target.SetComposition(u"1?2!", false);
  EXPECT_EQ(target.last_sent_composition(), u"1?2!");
  EXPECT_EQ(target.last_sent_composition_replacement_range(), gfx::Range(0, 1));

  // Commit should pass [0, 2] as the replacement range.
  target.CommitComposition(u"1?2!3", base::NullCallback());
  EXPECT_EQ(target.last_sent_commit(), u"1?2!3");
  EXPECT_EQ(target.last_sent_commit_replacement_range(), gfx::Range(0, 2));
}

TEST_F(DictationTargetTest, SuccessiveDictationPrependsWhitespace) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails(target_id, /*richly_editable=*/false));
  target.set_text_preceding_selection(u"This is a test.");

  target.SetComposition(u"This is another test.", true);
  EXPECT_EQ(target.last_sent_composition(), u" This is another test");
  EXPECT_EQ(target.last_sent_commit(), u"");

  target.CommitComposition(u"This is another test.", base::NullCallback());
  EXPECT_EQ(target.last_sent_composition(), u" This is another test");
  EXPECT_EQ(target.last_sent_commit(), u" This is another test");
}

TEST_F(DictationTargetTest, WhitespacePrependedWithPasteFallback) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails(target_id, /*richly_editable=*/true));
  target.set_text_preceding_selection(u"Hello.");

  // Multiline composition triggers paste fallback in richly editable targets.
  target.SetComposition(u"world\nagain", true);
  target.CommitComposition(u"world\nagain", base::NullCallback());
  EXPECT_EQ(target.last_sent_paste(), u" world\nagain");
}

TEST_F(DictationTargetTest, TargetTrimsTrailingPeriodForSingleSentence) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails(target_id, /*richly_editable=*/false));

  target.SetComposition(u"Jane Doe.", true);
  EXPECT_EQ(target.last_sent_composition(), u"Jane Doe");
  EXPECT_EQ(target.last_sent_commit(), u"");

  target.CommitComposition(u"Jane Doe.", base::NullCallback());
  EXPECT_EQ(target.last_sent_composition(), u"Jane Doe");
  EXPECT_EQ(target.last_sent_commit(), u"Jane Doe");
}

TEST_F(DictationTargetTest, TargetPreservesTrailingPeriodForMultipleSentences) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails(target_id, /*richly_editable=*/false));

  target.SetComposition(u"First sentence. Second sentence.", true);
  EXPECT_EQ(target.last_sent_composition(),
            u"First sentence. Second sentence.");
  EXPECT_EQ(target.last_sent_commit(), u"");

  target.CommitComposition(u"First sentence. Second sentence.",
                           base::NullCallback());
  EXPECT_EQ(target.last_sent_composition(),
            u"First sentence. Second sentence.");
  EXPECT_EQ(target.last_sent_commit(), u"First sentence. Second sentence.");
}

TEST_F(DictationTargetTest,
       TargetPreservesTrailingPeriodWhenSelectionEndsWithPeriod) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails(target_id, /*richly_editable=*/false));
  target.SetSelectedText(u"This is a test.");

  target.SetComposition(u"THIS IS A TEST.", true);
  EXPECT_EQ(target.last_sent_composition(), u"THIS IS A TEST.");

  target.CommitComposition(u"THIS IS A TEST.", base::NullCallback());
  EXPECT_EQ(target.last_sent_commit(), u"THIS IS A TEST.");
}

TEST_F(DictationTargetTest,
       TargetTrimsTrailingPeriodWhenSelectionHasNoTrailingPeriod) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  TestTarget target(TargetDetails(target_id, /*richly_editable=*/false));
  target.SetSelectedText(u"This is a test");

  target.SetComposition(u"THIS IS A TEST.", true);
  target.CommitComposition(u"THIS IS A TEST.", base::NullCallback());
  EXPECT_EQ(target.last_sent_commit(), u"THIS IS A TEST");
}

std::unique_ptr<CallbackTarget> MakeCallbackTarget(
    CallbackTarget::CommitCallback on_commit = base::DoNothing(),
    CallbackTarget::CompositionCallback on_composition = base::NullCallback(),
    tabs::TabInterface* host_tab = nullptr,
    std::optional<DictationUrlCategory> url_category = std::nullopt) {
  return std::make_unique<CallbackTarget>(
      host_tab, url_category, std::move(on_commit), std::move(on_composition));
}

TEST_F(DictationTargetTest,
       CallbackTargetIgnoresCompositionWithoutCallbackAndCommitsRaw) {
  std::optional<std::u16string> committed;
  std::unique_ptr<CallbackTarget> target =
      MakeCallbackTarget(base::BindLambdaForTesting(
          [&](std::u16string text) { committed = std::move(text); }));

  EXPECT_EQ(target->AsDomTarget(), nullptr);
  EXPECT_EQ(std::as_const(*target).AsDomTarget(), nullptr);
  EXPECT_EQ(target->CreateContextFetcher(), nullptr);
  EXPECT_EQ(target->GetGlobalDOMNodeId(), std::nullopt);
  EXPECT_EQ(target->GetHostTab(), nullptr);
  EXPECT_EQ(target->GetUrlCategory(), std::nullopt);

  // Without a composition callback, intermediate updates do not invoke
  // `on_commit` or trigger formatting.
  target->SetComposition(u"partial", /*is_final=*/false);
  target->SetComposition(u"final draft.", /*is_final=*/true);
  EXPECT_FALSE(committed.has_value());

  base::test::TestFuture<void> complete_future;
  target->CommitComposition(u"Explain this.", complete_future.GetCallback());
  EXPECT_EQ(committed, u"Explain this.");
  EXPECT_TRUE(complete_future.Wait());
}

TEST_F(DictationTargetTest,
       CallbackTargetForwardsPartialAndFinalCompositionWhenCallbackProvided) {
  std::vector<std::pair<std::u16string, bool>> compositions;
  std::optional<std::u16string> committed;
  std::unique_ptr<CallbackTarget> target =
      MakeCallbackTarget(base::BindLambdaForTesting([&](std::u16string text) {
                           committed = std::move(text);
                         }),
                         base::BindLambdaForTesting(
                             [&](const std::u16string& text, bool is_final) {
                               compositions.emplace_back(text, is_final);
                             }),
                         /*host_tab=*/nullptr, DictationUrlCategory::kGlic);

  target->SetComposition(u"hel", /*is_final=*/false);
  target->SetComposition(u"hello world", /*is_final=*/true);
  EXPECT_THAT(compositions,
              testing::ElementsAre(std::make_pair(u"hel", false),
                                   std::make_pair(u"hello world", true)));
  EXPECT_FALSE(committed.has_value());

  base::test::TestFuture<void> complete_future;
  target->CommitComposition(u"hello world.", complete_future.GetCallback());
  EXPECT_EQ(committed, u"hello world.");
  EXPECT_TRUE(complete_future.Wait());
}

TEST_F(DictationTargetTest,
       CallbackTargetReturnsHostTabAndUrlCategoryAndSkipsPageContext) {
  tabs::MockTabInterface tab;
  base::WeakPtrFactory<tabs::TabInterface> weak_factory(&tab);
  ON_CALL(tab, GetWeakPtr())
      .WillByDefault(testing::Return(weak_factory.GetWeakPtr()));

  std::unique_ptr<CallbackTarget> target =
      MakeCallbackTarget(base::DoNothing(), base::NullCallback(), &tab,
                         DictationUrlCategory::kGlic);
  EXPECT_EQ(target->GetHostTab(), &tab);
  EXPECT_EQ(target->GetUrlCategory(), DictationUrlCategory::kGlic);
  EXPECT_EQ(target->CreateContextFetcher(), nullptr);
  EXPECT_EQ(target->GetGlobalDOMNodeId(), std::nullopt);

  weak_factory.InvalidateWeakPtrs();
  EXPECT_EQ(target->GetHostTab(), nullptr);
}

TEST_F(DictationTargetTest, DomTargetReturnsSelfMetadataAndContextFetcher) {
  content::GlobalDOMNodeId target_id = MockTargetInMainFrame(1);
  DomTarget target(TargetDetails(target_id), /*show_partials=*/false);
  Target& base_target = target;
  EXPECT_EQ(base_target.AsDomTarget(), &target);
  EXPECT_EQ(std::as_const(base_target).AsDomTarget(), &target);
  EXPECT_NE(base_target.CreateContextFetcher(), nullptr);
  ASSERT_TRUE(base_target.GetGlobalDOMNodeId().has_value());
  EXPECT_EQ(base_target.GetGlobalDOMNodeId()->target_element_dom_id,
            target_id.target_element_dom_id);
}

TEST_F(DictationTargetTest, CallbackTargetSafeWhenCallbackDestroysTarget) {
  std::unique_ptr<CallbackTarget> target;
  std::optional<std::u16string> committed;
  target =
      MakeCallbackTarget(base::BindLambdaForTesting([&](std::u16string text) {
        committed = std::move(text);
        target.reset();
      }));

  base::test::TestFuture<void> complete_future;
  target->CommitComposition(u"hello", complete_future.GetCallback());
  EXPECT_EQ(target, nullptr);
  EXPECT_EQ(committed, u"hello");
  EXPECT_TRUE(complete_future.Wait());
}

TEST_F(DictationTargetTest,
       CallbackTargetSafeWhenCompositionCallbackDestroysTarget) {
  std::unique_ptr<CallbackTarget> target;
  std::optional<std::pair<std::u16string, bool>> received;
  target = MakeCallbackTarget(
      base::DoNothing(), base::BindLambdaForTesting(
                             [&](const std::u16string& text, bool is_final) {
                               received.emplace(text, is_final);
                               target.reset();
                             }));

  target->SetComposition(u"partial", /*is_final=*/true);
  EXPECT_EQ(target, nullptr);
  EXPECT_EQ(received, std::make_pair(std::u16string(u"partial"), true));
}

}  // namespace

}  // namespace dictation

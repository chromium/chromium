// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/browser/text_selection_context_menu_observer.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/test/scoped_icu_locale.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/icu_test_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/renderer_context_menu/mock_render_view_context_menu.h"
#include "chrome/browser/text_selection/browser/manual_surrounding_text_local_frame.h"
#include "chrome/browser/text_selection/browser/selection_action_presenter.h"
#include "chrome/browser/text_selection/browser/selection_action_provider.h"
#include "chrome/browser/text_selection/browser/text_selection_action_tab_helper.h"
#include "chrome/browser/text_selection/browser/text_selection_service.h"
#include "chrome/browser/text_selection/browser/text_selection_service_factory.h"
#include "chrome/browser/text_selection/composite_selection_classifier.h"
#include "chrome/browser/text_selection/features.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/clipboard_types.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"

namespace text_selection {
namespace {

using ::testing::Return;
using ::testing::ReturnRef;

void FlushCurrentSequence() {
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

class RecordingSelectionActionPresenter : public SelectionActionPresenter {
 public:
  void Show(tabs::TabInterface& tab,
            content::RenderFrameHost& source_frame,
            const gfx::Rect& anchor_rect_in_screen,
            const SelectionAction& primary_action,
            const ClassifiedSelection& selection) override {
    ++show_count_;
  }

  void Hide() override { ++hide_count_; }

  int show_count() const { return show_count_; }
  int hide_count() const { return hide_count_; }

 private:
  int show_count_ = 0;
  int hide_count_ = 0;
};

class CustomLabelActionProvider : public SelectionActionProvider {
 public:
  explicit CustomLabelActionProvider(std::u16string menu_label)
      : menu_label_(std::move(menu_label)) {}

  base::flat_set<SelectionCategory> GetEligibleCategories(
      const tabs::TabInterface& source_tab) const override {
    return {SelectionCategory::kForeignTimezone};
  }

  std::optional<SelectionAction> BuildAction(
      const tabs::TabInterface& source_tab,
      const ClassifiedSelection& selection) override {
    return SelectionAction(u"Pill", menu_label_, u"Accessible", *this);
  }

  void ExecuteAction(tabs::TabInterface& source_tab,
                     content::RenderFrameHost& source_frame,
                     const ClassifiedSelection& selection) override {}

 private:
  std::u16string menu_label_;
};

class SubframeAwareMockContextMenu : public MockRenderViewContextMenu {
 public:
  explicit SubframeAwareMockContextMenu(bool incognito)
      : MockRenderViewContextMenu(incognito) {}

  void set_render_frame_host(content::RenderFrameHost* rfh) {
    rfh_id_ = rfh ? rfh->GetGlobalId() : content::GlobalRenderFrameHostId();
  }

  content::RenderFrameHost* GetRenderFrameHost() const override {
    if (content::RenderFrameHost* rfh =
            content::RenderFrameHost::FromID(rfh_id_)) {
      return rfh;
    }
    return MockRenderViewContextMenu::GetRenderFrameHost();
  }

 private:
  content::GlobalRenderFrameHostId rfh_id_;
};

// Owns a mock context menu and observer pair, guaranteeing the raw observer
// pointer on `MockRenderViewContextMenu` is cleared before teardown even if an
// assertion aborts a test early.
class ScopedMenuAndObserver {
 public:
  ScopedMenuAndObserver(content::WebContents* web_contents,
                        content::RenderFrameHost* rfh)
      : menu_(std::make_unique<SubframeAwareMockContextMenu>(
            /*incognito=*/false)) {
    menu_->set_web_contents(web_contents);
    menu_->set_render_frame_host(rfh);
    observer_ = TextSelectionContextMenuObserver::Create(menu_.get());
    if (observer_) {
      menu_->SetObserver(observer_.get());
    }
  }

  ~ScopedMenuAndObserver() {
    if (menu_) {
      menu_->SetObserver(nullptr);
    }
  }

  SubframeAwareMockContextMenu* menu() { return menu_.get(); }
  TextSelectionContextMenuObserver* observer() { return observer_.get(); }

 private:
  std::unique_ptr<SubframeAwareMockContextMenu> menu_;
  std::unique_ptr<TextSelectionContextMenuObserver> observer_;
};

// Initialized before `ChromeRenderViewHostTestHarness` constructs
// `content::BrowserTaskEnvironment` (and destroyed after it) to avoid TSan
// races with ThreadPool reads of `base::FeatureList` or global ICU defaults.
class ScopedFeatureAndLocaleHolder {
 protected:
  explicit ScopedFeatureAndLocaleHolder(bool enable_feature) {
    if (enable_feature) {
      scoped_feature_list_.InitAndEnableFeature(
          features::kTextSelectionActions);
    } else {
      scoped_feature_list_.InitAndDisableFeature(
          features::kTextSelectionActions);
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::i18n::ScopedDefaultIcuLocale scoped_locale_{
      base::i18n::GetKnownLanguageTag("en-US")};
  base::test::ScopedRestoreDefaultTimezone scoped_tz_{"America/Los_Angeles"};
};

class TextSelectionContextMenuObserverTestBase
    : private ScopedFeatureAndLocaleHolder,
      public ChromeRenderViewHostTestHarness {
 public:
  explicit TextSelectionContextMenuObserverTestBase(bool enable_feature)
      : ScopedFeatureAndLocaleHolder(enable_feature) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    ui::TestClipboard::CreateForCurrentThread();
    NavigateAndCommit(GURL("https://example.com/"));
    FocusWebContentsOnMainFrame();

    ON_CALL(tab_, GetContents()).WillByDefault(Return(web_contents()));
    ON_CALL(tab_, GetProfile()).WillByDefault(Return(profile()));
    ON_CALL(tab_, IsActivated()).WillByDefault(Return(true));
    ON_CALL(tab_, IsInNormalWindow()).WillByDefault(Return(true));
    ON_CALL(tab_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(user_data_host_));
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(), &tab_);

    auto presenter = std::make_unique<RecordingSelectionActionPresenter>();
    presenter_ = presenter.get();
    helper_ = std::make_unique<TextSelectionActionTabHelper>(
        tab_, web_contents(), base::DoNothing(), std::move(presenter));
    helper_->SetSelectionBoundsProviderForTesting(base::BindRepeating(
        [](content::RenderFrameHost*) -> std::optional<gfx::Rect> {
          return gfx::Rect(100, 120, 80, 20);
        }));
  }

  void TearDown() override {
    presenter_ = nullptr;
    helper_.reset();
    for (const auto& fake_frame : fake_frames_) {
      while (fake_frame->has_pending_callback()) {
        fake_frame->Reply(u"", 0, 0);
      }
    }
    if (web_contents()) {
      web_contents()->RemoveUserData(
          tabs::TabLookupFromWebContents::UserDataKey());
    }
    DeleteContents();
    FlushCurrentSequence();
    fake_frames_.clear();
    ui::Clipboard::DestroyClipboardForCurrentThread();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  ManualSurroundingTextLocalFrame& AttachFakeLocalFrame(
      content::RenderFrameHost* rfh) {
    content::RenderFrameHostTester::For(rfh)->ResetLocalFrame();
    fake_frames_.push_back(std::make_unique<ManualSurroundingTextLocalFrame>());
    fake_frames_.back()->Init(rfh->GetRemoteAssociatedInterfaces());
    return *fake_frames_.back();
  }

  void NotifyTextSelectionChanged(content::RenderFrameHost* rfh,
                                  std::u16string_view selected_text) {
    // Mirror `RenderFrameHostImpl::TextSelectionChanged()`, which lazily
    // registers `rfh`'s view with `TextInputManager` before dispatching the
    // `WebContentsObserver` callback.
    if (content::RenderWidgetHostView* view = rfh->GetView()) {
      std::ignore = view->GetSelectedText();
    }
    static_cast<content::WebContentsObserver*>(helper_.get())
        ->OnTextSelectionChanged(rfh, selected_text);
  }

  void InstallCustomLabelProvider(std::u16string menu_label) {
    TextSelectionServiceFactory::GetInstance()
        ->SetTestingSubclassFactoryAndUse<TextSelectionService>(
            browser_context(),
            base::BindOnce(
                [](std::u16string label, content::BrowserContext* context)
                    -> std::unique_ptr<TextSelectionService> {
                  std::vector<std::unique_ptr<SelectionActionProvider>>
                      providers;
                  providers.push_back(
                      std::make_unique<CustomLabelActionProvider>(
                          std::move(label)));
                  return std::make_unique<TextSelectionService>(
                      CompositeSelectionClassifier::CreateDefault(),
                      std::move(providers));
                },
                std::move(menu_label)));
  }

  tabs::MockTabInterface tab_;
  ui::UnownedUserDataHost user_data_host_;
  std::unique_ptr<TextSelectionActionTabHelper> helper_;
  raw_ptr<RecordingSelectionActionPresenter> presenter_ = nullptr;
  std::vector<std::unique_ptr<ManualSurroundingTextLocalFrame>> fake_frames_;
};

class TextSelectionContextMenuObserverTest
    : public TextSelectionContextMenuObserverTestBase {
 public:
  TextSelectionContextMenuObserverTest()
      : TextSelectionContextMenuObserverTestBase(/*enable_feature=*/true) {}
};

class TextSelectionContextMenuObserverDisabledTest
    : public TextSelectionContextMenuObserverTestBase {
 public:
  TextSelectionContextMenuObserverDisabledTest()
      : TextSelectionContextMenuObserverTestBase(/*enable_feature=*/false) {}
};

TEST_F(TextSelectionContextMenuObserverDisabledTest,
       CreateReturnsNullWhenFeatureDisabled) {
  SubframeAwareMockContextMenu menu(/*incognito=*/false);
  menu.set_web_contents(web_contents());
  menu.set_render_frame_host(main_rfh());
  EXPECT_EQ(TextSelectionContextMenuObserver::Create(&menu), nullptr);
  EXPECT_EQ(TextSelectionContextMenuObserver::Create(nullptr), nullptr);
}

TEST_F(TextSelectionContextMenuObserverTest,
       CreateReturnsNullForNullProxyNullContentsOrNonTabContents) {
  EXPECT_EQ(TextSelectionContextMenuObserver::Create(nullptr), nullptr);

  SubframeAwareMockContextMenu null_contents_menu(/*incognito=*/false);
  EXPECT_EQ(TextSelectionContextMenuObserver::Create(&null_contents_menu),
            nullptr);

  std::unique_ptr<content::WebContents> non_tab_contents =
      CreateTestWebContents();
  SubframeAwareMockContextMenu non_tab_menu(/*incognito=*/false);
  non_tab_menu.set_web_contents(non_tab_contents.get());
  EXPECT_EQ(TextSelectionContextMenuObserver::Create(&non_tab_menu), nullptr);
}

TEST_F(TextSelectionContextMenuObserverTest,
       AppendsCachedActionMatchesNbspCrLfGuardsCommandsAndExecutesAfterClose) {
  ManualSurroundingTextLocalFrame& fake_frame =
      AttachFakeLocalFrame(main_rfh());

  // `OnTextSelectionChanged` normalizes NBSP to space and may carry `\r\n` on
  // Windows, whereas `ContextMenuParams::selection_text` preserves `U+00A0`
  // and `\n`.
  NotifyTextSelectionChanged(main_rfh(), u"Meet\r\n3:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  fake_frame.Reply(u"Meet\n3:00\u00A0PM\u00A0CET.", 0, 16);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->GetCurrentMatch().has_value(); }));
  EXPECT_EQ(presenter_->show_count(), 1);

  const int hides_before_menu = presenter_->hide_count();

  ScopedMenuAndObserver menu_observer(web_contents(), main_rfh());
  ASSERT_NE(menu_observer.observer(), nullptr);

  content::ContextMenuParams params;
  params.selection_text = u"  Meet\n3:00\u00A0PM\u00A0CET  ";
  menu_observer.observer()->InitMenu(params);
  // Duplicate `InitMenu()` calls are ignored rather than adding a second item.
  menu_observer.observer()->InitMenu(params);

  EXPECT_GT(presenter_->hide_count(), hides_before_menu);
  ASSERT_EQ(menu_observer.menu()->GetMenuSize(), 1u);
  MockRenderViewContextMenu::MockMenuItem item;
  ASSERT_TRUE(menu_observer.menu()->GetMenuItem(0, &item));
  EXPECT_EQ(item.command_id, IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION);
  EXPECT_TRUE(item.enabled);
  EXPECT_FALSE(item.hidden);
  EXPECT_TRUE(menu_observer.observer()->IsCommandIdSupported(
      IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION));
  EXPECT_TRUE(menu_observer.observer()->IsCommandIdEnabled(
      IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION));
  EXPECT_TRUE(menu_observer.observer()->IsCommandIdVisible(
      IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION));
  EXPECT_FALSE(
      menu_observer.observer()->IsCommandIdSupported(IDC_CONTENT_CONTEXT_COPY));
  EXPECT_FALSE(
      menu_observer.observer()->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_COPY));
  EXPECT_FALSE(
      menu_observer.observer()->IsCommandIdVisible(IDC_CONTENT_CONTEXT_COPY));
  EXPECT_TRUE(item.title.starts_with(u"Copy "));
  EXPECT_TRUE(item.title.ends_with(u"PST") || item.title.ends_with(u"PDT"));

  // Executing an unrelated command ID is a no-op even when a match is active.
  menu_observer.observer()->ExecuteCommand(IDC_CONTENT_CONTEXT_COPY);
  FlushCurrentSequence();
  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  EXPECT_TRUE(ui::clipboard_test_util::ReadText(
                  clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr)
                  .empty());

  // Platforms may notify `OnMenuClosed()` immediately before dispatching
  // `ExecuteCommand()`; execution must still succeed while the originating
  // document remains active.
  menu_observer.observer()->OnMenuClosed();
  menu_observer.observer()->ExecuteCommand(
      IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !ui::clipboard_test_util::ReadText(
                clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr)
                .empty();
  }));
  const std::u16string copied = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr);
  EXPECT_TRUE(copied.ends_with(u"PST") || copied.ends_with(u"PDT"));
}

TEST_F(TextSelectionContextMenuObserverTest,
       UpdatesHiddenPlaceholderOnMatchAndCancelsOnCloseNavigationOrDetach) {
  ManualSurroundingTextLocalFrame& fake_frame =
      AttachFakeLocalFrame(main_rfh());

  // Non-matching in-flight classification (local timezone) leaves the
  // placeholder hidden and disabled.
  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM PT");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  {
    ScopedMenuAndObserver non_match(web_contents(), main_rfh());
    ASSERT_NE(non_match.observer(), nullptr);
    content::ContextMenuParams params;
    params.selection_text = u"3:00 PM PT";
    non_match.observer()->InitMenu(params);
    ASSERT_EQ(non_match.menu()->GetMenuSize(), 1u);
    EXPECT_FALSE(non_match.observer()->IsCommandIdVisible(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION));

    fake_frame.Reply(u"Local call at 3:00 PM PT.", 14, 24);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return !helper_->IsClassificationInFlightForSelection(u"3:00 PM PT");
    }));
    EXPECT_FALSE(non_match.observer()->IsCommandIdEnabled(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION));
    EXPECT_FALSE(non_match.observer()->IsCommandIdVisible(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION));
  }

  // Matching in-flight classification reveals and enables the menu item while
  // suppressing the floating pill for this selection sequence.
  NotifyTextSelectionChanged(main_rfh(), u"15:00 UTC");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  {
    ScopedMenuAndObserver match(web_contents(), main_rfh());
    ASSERT_NE(match.observer(), nullptr);
    content::ContextMenuParams params;
    params.selection_text = u"15:00\u00A0UTC";
    const int shows_before_menu = presenter_->show_count();
    match.observer()->InitMenu(params);

    ASSERT_EQ(match.menu()->GetMenuSize(), 1u);
    MockRenderViewContextMenu::MockMenuItem item;
    ASSERT_TRUE(match.menu()->GetMenuItem(0, &item));
    EXPECT_EQ(item.command_id, IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION);
    EXPECT_FALSE(item.enabled);
    EXPECT_FALSE(match.observer()->IsCommandIdVisible(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION));

    fake_frame.Reply(u"Starts at 15:00 UTC.", 10, 19);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return match.observer()->IsCommandIdEnabled(
          IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION);
    }));
    EXPECT_EQ(presenter_->show_count(), shows_before_menu);
    ASSERT_TRUE(match.menu()->GetMenuItem(0, &item));
    EXPECT_TRUE(item.enabled);
    EXPECT_FALSE(item.hidden);
    EXPECT_TRUE(match.observer()->IsCommandIdVisible(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION));
    EXPECT_TRUE(item.title.starts_with(u"Copy "));
  }

  // Closing the menu before in-flight classification finishes suppresses any
  // late reveal.
  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  {
    ScopedMenuAndObserver closed_early(web_contents(), main_rfh());
    ASSERT_NE(closed_early.observer(), nullptr);
    content::ContextMenuParams params;
    params.selection_text = u"3:00 PM CET";
    closed_early.observer()->InitMenu(params);
    ASSERT_EQ(closed_early.menu()->GetMenuSize(), 1u);
    closed_early.observer()->OnMenuClosed();

    fake_frame.Reply(u"3:00 PM CET", 0, 11);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return helper_->GetCurrentMatch().has_value(); }));
    EXPECT_FALSE(closed_early.observer()->IsCommandIdEnabled(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION));
    EXPECT_FALSE(closed_early.observer()->IsCommandIdVisible(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION));
  }

  // Navigating away while in-flight classification is pending prevents reveal.
  NotifyTextSelectionChanged(main_rfh(), u"4:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  {
    ScopedMenuAndObserver navigated(web_contents(), main_rfh());
    ASSERT_NE(navigated.observer(), nullptr);
    content::ContextMenuParams params;
    params.selection_text = u"4:00 PM CET";
    navigated.observer()->InitMenu(params);
    ASSERT_EQ(navigated.menu()->GetMenuSize(), 1u);

    NavigateAndCommit(GURL("https://other.example/"));
    FocusWebContentsOnMainFrame();
    fake_frame.Reply(u"4:00 PM CET", 0, 11);
    FlushCurrentSequence();
    EXPECT_FALSE(navigated.observer()->IsCommandIdEnabled(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION));
    EXPECT_FALSE(navigated.observer()->IsCommandIdVisible(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION));
  }
}

TEST_F(TextSelectionContextMenuObserverTest,
       DismissesPillOnEditableOrEmptyAndRejectsNullCrossPageOrSpoofedFrames) {
  ManualSurroundingTextLocalFrame& fake_frame =
      AttachFakeLocalFrame(main_rfh());

  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  fake_frame.Reply(u"Standup at 3:00 PM CET.", 11, 22);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->GetCurrentMatch().has_value(); }));
  ASSERT_EQ(presenter_->show_count(), 1);

  // Editable menu adds 0 items while dismissing the visible pill so it never
  // overlaps the context menu.
  {
    const int hides_before = presenter_->hide_count();
    ScopedMenuAndObserver editable(web_contents(), main_rfh());
    ASSERT_NE(editable.observer(), nullptr);
    content::ContextMenuParams params;
    params.selection_text = u"3:00 PM CET";
    params.is_editable = true;
    editable.observer()->InitMenu(params);
    EXPECT_EQ(editable.menu()->GetMenuSize(), 0u);
    EXPECT_GT(presenter_->hide_count(), hides_before);
  }

  // Whitespace-only selection adds 0 items and still dismisses any visible
  // pill.
  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  fake_frame.Reply(u"Standup at 3:00 PM CET.", 11, 22);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->GetCurrentMatch().has_value(); }));
  {
    const int hides_before = presenter_->hide_count();
    ScopedMenuAndObserver whitespace(web_contents(), main_rfh());
    ASSERT_NE(whitespace.observer(), nullptr);
    content::ContextMenuParams params;
    params.selection_text = u" \t\n ";
    whitespace.observer()->InitMenu(params);
    EXPECT_EQ(whitespace.menu()->GetMenuSize(), 0u);
    EXPECT_GT(presenter_->hide_count(), hides_before);
  }

  // Null `GetRenderFrameHost()` (e.g., frame destroyed before `InitMenu()`)
  // fails closed instead of attributing execution to `primary_rfh`.
  {
    ScopedMenuAndObserver null_rfh(web_contents(), /*rfh=*/nullptr);
    ASSERT_NE(null_rfh.observer(), nullptr);
    content::ContextMenuParams params;
    params.selection_text = u"3:00 PM CET";
    null_rfh.observer()->InitMenu(params);
    EXPECT_EQ(null_rfh.menu()->GetMenuSize(), 0u);
  }

  // A `RenderFrameHost` belonging to another `WebContents` fails closed.
  std::unique_ptr<content::WebContents> other_contents =
      CreateTestWebContents();
  content::WebContentsTester::For(other_contents.get())
      ->NavigateAndCommit(GURL("https://other-tab.example/"));
  {
    ScopedMenuAndObserver cross_wc(web_contents(),
                                   other_contents->GetPrimaryMainFrame());
    ASSERT_NE(cross_wc.observer(), nullptr);
    content::ContextMenuParams params;
    params.selection_text = u"3:00 PM CET";
    cross_wc.observer()->InitMenu(params);
    EXPECT_EQ(cross_wc.menu()->GetMenuSize(), 0u);
  }

  // Cross-origin iframe on the same page sending identical `selection_text`
  // must not adopt the main frame's cached entity match.
  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://iframe.example/spoof"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("subframe"));
  ASSERT_NE(subframe, nullptr);
  {
    ScopedMenuAndObserver spoofed_iframe(web_contents(), subframe);
    ASSERT_NE(spoofed_iframe.observer(), nullptr);
    content::ContextMenuParams params;
    params.selection_text = u"3:00 PM CET";
    spoofed_iframe.observer()->InitMenu(params);
    EXPECT_EQ(spoofed_iframe.menu()->GetMenuSize(), 0u);
  }
}

TEST_F(TextSelectionContextMenuObserverTest,
       BlocksExecutionAfterNavigationDetachOrTabDetachAndAttributesSubframe) {
  ManualSurroundingTextLocalFrame& fake_frame =
      AttachFakeLocalFrame(main_rfh());

  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  fake_frame.Reply(u"Standup at 3:00 PM CET.", 11, 22);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->GetCurrentMatch().has_value(); }));

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  content::ContextMenuParams params;
  params.selection_text = u"3:00 PM CET";

  // Navigating to a different origin while the menu stays open must prevent
  // `ExecuteCommand()` from writing or evaluating policy against the new page.
  {
    ScopedMenuAndObserver nav_observer(web_contents(), main_rfh());
    ASSERT_NE(nav_observer.observer(), nullptr);
    nav_observer.observer()->InitMenu(params);
    ASSERT_TRUE(nav_observer.observer()->IsCommandIdEnabled(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION));

    NavigateAndCommit(GURL("https://allowed.example/"));
    nav_observer.observer()->ExecuteCommand(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION);
    FlushCurrentSequence();
    EXPECT_TRUE(ui::clipboard_test_util::ReadText(
                    clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr)
                    .empty());
  }

  // Cross-origin subframe selection attributes `source.render_frame_host()` to
  // the iframe while the DTE carries the top-level page URL (per
  // `CreateClipboardEndpoint()`).
  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://iframe.example/widget"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("subframe"));
  ASSERT_NE(subframe, nullptr);
  FocusWebContentsOnFrame(subframe);
  ManualSurroundingTextLocalFrame& fake_subframe =
      AttachFakeLocalFrame(subframe);
  NotifyTextSelectionChanged(subframe, u"3:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_subframe.has_pending_callback(); }));
  fake_subframe.Reply(u"Meet at 3:00 PM CET.", 8, 19);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->GetCurrentMatch().has_value(); }));

  {
    ScopedMenuAndObserver subframe_observer(web_contents(), subframe);
    ASSERT_NE(subframe_observer.observer(), nullptr);
    subframe_observer.observer()->InitMenu(params);
    subframe_observer.observer()->ExecuteCommand(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return !ui::clipboard_test_util::ReadText(
                  clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr)
                  .empty();
    }));
    base::test::TestFuture<content::ClipboardEndpoint> source_future;
    content::GetSourceClipboardEndpoint(/*data_dst=*/nullptr,
                                        ui::ClipboardBuffer::kCopyPaste,
                                        source_future.GetCallback());
    const content::ClipboardEndpoint& source = source_future.Get();
    EXPECT_EQ(source.render_frame_host(), subframe);
    ASSERT_TRUE(source.data_transfer_endpoint().has_value());
    ASSERT_TRUE(source.data_transfer_endpoint()->IsUrlType());
    EXPECT_EQ(*source.data_transfer_endpoint()->GetURL(),
              GURL("https://allowed.example/"));

    // Detaching the originating subframe prevents subsequent execution even
    // while the primary main frame remains alive.
    clipboard->Clear(ui::ClipboardBuffer::kCopyPaste);
    content::RenderFrameHostTester::For(subframe)->Detach();
    subframe_observer.observer()->ExecuteCommand(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION);
    FlushCurrentSequence();
    EXPECT_TRUE(ui::clipboard_test_util::ReadText(
                    clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr)
                    .empty());
  }

  // Detaching the tab (`TabLookupFromWebContents` removed) blocks execution.
  FocusWebContentsOnMainFrame();
  ManualSurroundingTextLocalFrame& allowed_main_frame =
      AttachFakeLocalFrame(main_rfh());
  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return allowed_main_frame.has_pending_callback(); }));
  allowed_main_frame.Reply(u"Standup at 3:00 PM CET.", 11, 22);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->GetCurrentMatch().has_value(); }));
  {
    ScopedMenuAndObserver tab_detached(web_contents(), main_rfh());
    ASSERT_NE(tab_detached.observer(), nullptr);
    tab_detached.observer()->InitMenu(params);
    ASSERT_TRUE(tab_detached.observer()->IsCommandIdEnabled(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION));
    web_contents()->RemoveUserData(
        tabs::TabLookupFromWebContents::UserDataKey());
    tab_detached.observer()->ExecuteCommand(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION);
    FlushCurrentSequence();
    EXPECT_TRUE(ui::clipboard_test_util::ReadText(
                    clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr)
                    .empty());
  }
}

TEST_F(TextSelectionContextMenuObserverTest,
       EscapesAmpersandsPerPlatformAndSkipsEmptyMenuLabel) {
  ManualSurroundingTextLocalFrame& fake_frame =
      AttachFakeLocalFrame(main_rfh());

  InstallCustomLabelProvider(u"Copy A & B");

  // Cached `InitMenu()` always escapes `&` to `&&` for menu construction.
  NotifyTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  fake_frame.Reply(u"Standup at 3:00 PM CET.", 11, 22);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return helper_->GetCurrentMatch().has_value(); }));
  {
    ScopedMenuAndObserver cached(web_contents(), main_rfh());
    ASSERT_NE(cached.observer(), nullptr);
    content::ContextMenuParams params;
    params.selection_text = u"3:00 PM CET";
    cached.observer()->InitMenu(params);
    ASSERT_EQ(cached.menu()->GetMenuSize(), 1u);
    MockRenderViewContextMenu::MockMenuItem item;
    ASSERT_TRUE(cached.menu()->GetMenuItem(0, &item));
    EXPECT_EQ(item.title, u"Copy A && B");
  }

  // In-flight `OnClassificationComplete()` passes unescaped labels on macOS
  // (where `UpdateToolkitMenuItem` assigns `item.title` verbatim) and escaped
  // labels on non-macOS platforms.
  NotifyTextSelectionChanged(main_rfh(), u"15:00 UTC");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  {
    ScopedMenuAndObserver async_menu(web_contents(), main_rfh());
    ASSERT_NE(async_menu.observer(), nullptr);
    content::ContextMenuParams params;
    params.selection_text = u"15:00 UTC";
    async_menu.observer()->InitMenu(params);
    ASSERT_EQ(async_menu.menu()->GetMenuSize(), 1u);

    fake_frame.Reply(u"Starts at 15:00 UTC.", 10, 19);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return async_menu.observer()->IsCommandIdEnabled(
          IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION);
    }));
    MockRenderViewContextMenu::MockMenuItem item;
    ASSERT_TRUE(async_menu.menu()->GetMenuItem(0, &item));
#if BUILDFLAG(IS_MAC)
    EXPECT_EQ(item.title, u"Copy A & B");
#else
    EXPECT_EQ(item.title, u"Copy A && B");
#endif
  }

  // An empty `menu_label` adds no cached item and keeps an in-flight
  // placeholder hidden and disabled.
  InstallCustomLabelProvider(std::u16string());
  {
    ScopedMenuAndObserver empty_cached(web_contents(), main_rfh());
    ASSERT_NE(empty_cached.observer(), nullptr);
    content::ContextMenuParams params;
    params.selection_text = u"15:00 UTC";
    empty_cached.observer()->InitMenu(params);
    EXPECT_EQ(empty_cached.menu()->GetMenuSize(), 0u);
  }

  NotifyTextSelectionChanged(main_rfh(), u"5:00 PM CET");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_frame.has_pending_callback(); }));
  {
    ScopedMenuAndObserver empty_async(web_contents(), main_rfh());
    ASSERT_NE(empty_async.observer(), nullptr);
    content::ContextMenuParams params;
    params.selection_text = u"5:00 PM CET";
    empty_async.observer()->InitMenu(params);
    ASSERT_EQ(empty_async.menu()->GetMenuSize(), 1u);

    fake_frame.Reply(u"Starts at 5:00 PM CET.", 10, 21);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return helper_->GetCurrentMatch().has_value(); }));
    EXPECT_FALSE(empty_async.observer()->IsCommandIdEnabled(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION));
    EXPECT_FALSE(empty_async.observer()->IsCommandIdVisible(
        IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION));
  }
}

}  // namespace
}  // namespace text_selection

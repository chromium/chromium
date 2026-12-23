// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"

#include <memory>
#include <string_view>
#include <utility>

#include "base/check_deref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/views/location_bar/omnibox_popup_file_selector.h"
#include "chrome/browser/ui/views/omnibox/omnibox_context_menu.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_delegate.h"
#include "chrome/browser/ui/views/omnibox/test_location_bar.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/omnibox/browser/test_omnibox_client.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_web_contents_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/focus/focus_search.h"
#include "ui/views/view.h"
#include "ui/views/widget/scoped_widget.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

namespace {

std::unique_ptr<views::View> CreateFocusableView() {
  auto view = std::make_unique<views::View>();
  view->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
  return view;
}

class FakePresenterDelegate : public OmniboxPopupPresenterDelegate {
 public:
  FakePresenterDelegate(views::Widget* location_bar_widget,
                        views::View* focus_restore_view)
      : location_bar_widget_(location_bar_widget),
        focus_restore_view_(CHECK_DEREF(focus_restore_view)) {}
  FakePresenterDelegate(const FakePresenterDelegate&) = delete;
  FakePresenterDelegate& operator=(const FakePresenterDelegate&) = delete;
  ~FakePresenterDelegate() override = default;

  // OmniboxPopupPresenterDelegate:
  views::Widget* GetLocationBarWidget() override {
    return location_bar_widget_;
  }
  OmniboxPopupFileSelector* GetOmniboxPopupFileSelector() const override {
    return nullptr;
  }
  OmniboxPopupAimPresenter* GetOmniboxPopupAimPresenter() const override {
    return nullptr;
  }
  views::View* GetLocationBarFocusRestoreView() override {
    return &focus_restore_view_.get();
  }
  bool is_full_webui_omnibox() const override { return true; }

 private:
  raw_ptr<views::Widget> location_bar_widget_ = nullptr;
  const raw_ref<views::View> focus_restore_view_;
};

class FixedResultFocusSearch : public views::FocusSearch {
 public:
  explicit FixedResultFocusSearch(views::View* result)
      : views::FocusSearch(/*root=*/nullptr,
                           /*cycle=*/false,
                           /*accessibility_mode=*/false),
        result_(result) {}
  FixedResultFocusSearch(const FixedResultFocusSearch&) = delete;
  FixedResultFocusSearch& operator=(const FixedResultFocusSearch&) = delete;
  ~FixedResultFocusSearch() override = default;

  // views::FocusSearch:
  views::View* FindNextFocusableView(
      views::View* starting_view,
      SearchDirection search_direction,
      TraversalDirection traversal_direction,
      StartingViewPolicy check_starting_view,
      AnchoredDialogPolicy can_go_into_anchored_dialog,
      views::FocusTraversable** focus_traversable,
      views::View** focus_traversable_view) override {
    last_starting_view_ = starting_view;
    *focus_traversable = nullptr;
    *focus_traversable_view = nullptr;
    return result_;
  }

  views::View* last_starting_view() const { return last_starting_view_; }

 private:
  raw_ptr<views::View> result_ = nullptr;
  raw_ptr<views::View> last_starting_view_ = nullptr;
};

class FakeParentFocusTraversable : public views::FocusTraversable {
 public:
  explicit FakeParentFocusTraversable(views::View* result)
      : focus_search_(result) {}
  FakeParentFocusTraversable(const FakeParentFocusTraversable&) = delete;
  FakeParentFocusTraversable& operator=(const FakeParentFocusTraversable&) =
      delete;
  ~FakeParentFocusTraversable() override = default;

  // views::FocusTraversable:
  views::FocusSearch* GetFocusSearch() override { return &focus_search_; }
  views::FocusTraversable* GetFocusTraversableParent() override {
    return nullptr;
  }
  views::View* GetFocusTraversableParentView() override { return nullptr; }

  views::View* last_starting_view() const {
    return focus_search_.last_starting_view();
  }

 private:
  FixedResultFocusSearch focus_search_;
};

class TestOmniboxPopupWebUIBaseContent : public OmniboxPopupWebUIBaseContent {
  METADATA_HEADER(TestOmniboxPopupWebUIBaseContent,
                  OmniboxPopupWebUIBaseContent)

 public:
  TestOmniboxPopupWebUIBaseContent(LocationBar* location_bar,
                                   OmniboxController* controller)
      : OmniboxPopupWebUIBaseContent(/*content_delegate=*/nullptr,
                                     location_bar,
                                     controller,
                                     /*top_rounded_corners=*/true) {}
  TestOmniboxPopupWebUIBaseContent(const TestOmniboxPopupWebUIBaseContent&) =
      delete;
  TestOmniboxPopupWebUIBaseContent& operator=(
      const TestOmniboxPopupWebUIBaseContent&) = delete;
  ~TestOmniboxPopupWebUIBaseContent() override = default;

  // OmniboxPopupWebUIBaseContent:
  void OnContextMenuClosed() override {}
  void Clear() override {}
  std::string_view GetMetricPrefix() const override { return "TestPrefix"; }
};

BEGIN_METADATA(TestOmniboxPopupWebUIBaseContent)
END_METADATA

class OmniboxPopupWebUIBaseContentTest : public ChromeViewsTestBase {
 public:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    profile_ = TestingProfile::Builder().Build();
    location_bar_.set_profile(profile_.get());
    controller_ = std::make_unique<OmniboxController>(
        std::make_unique<TestOmniboxClient>());
    web_contents_ = web_contents_factory_.CreateWebContents(profile_.get());
  }

  void TearDown() override {
    content_.reset();
    web_contents_factory_.DestroyWebContents(web_contents_.ExtractAsDangling());
    controller_.reset();
    location_bar_.set_profile(nullptr);
    profile_.reset();
    ChromeViewsTestBase::TearDown();
  }

 protected:
  struct HostedPopup {
    std::unique_ptr<views::Widget> widget;
    raw_ptr<TestOmniboxPopupWebUIBaseContent> content = nullptr;
  };

  struct AnchoredBubble {
    views::ScopedWidget widget;
    raw_ptr<views::View> button = nullptr;
  };

  AnchoredBubble CreateAnchoredBubble(views::View* anchor_view) {
    auto bubble_delegate =
        std::make_unique<views::BubbleDialogDelegate>(anchor_view);
    bubble_delegate->SetButtons(
        static_cast<int>(ui::mojom::DialogButton::kNone));
    views::View* button =
        bubble_delegate->SetContentsView(CreateFocusableView());
    views::ScopedWidget widget =
        views::BubbleDialogDelegate::CreateScopedBubble(
            std::move(bubble_delegate));
    widget->ShowInactive();
    return {std::move(widget), button};
  }

  std::unique_ptr<views::Widget> CreateTopLevelWidget() {
    auto widget =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    widget->widget_delegate()->SetFocusTraversesOut(false);
    widget->SetContentsView(std::make_unique<views::View>());
    widget->Show();
    return widget;
  }

  std::unique_ptr<views::Widget> CreateChildOverlayWidget(
      views::Widget* parent_widget) {
    views::Widget::InitParams params =
        CreateParamsForTestWidget(views::Widget::InitParams::TYPE_CONTROL);
    params.ownership = views::Widget::InitParams::CLIENT_OWNS_WIDGET;
    params.child = true;
    params.parent = parent_widget->GetNativeView();
    auto widget = std::make_unique<views::Widget>();
    widget->Init(std::move(params));
    widget->SetContentsView(std::make_unique<views::View>());
    widget->Show();
    return widget;
  }

  std::unique_ptr<TestOmniboxPopupWebUIBaseContent> CreateContent(
      OmniboxPopupPresenterDelegate* presenter_delegate) {
    location_bar_.set_presenter_delegate(presenter_delegate);
    auto content = std::make_unique<TestOmniboxPopupWebUIBaseContent>(
        &location_bar_, controller_.get());
    location_bar_.set_presenter_delegate(nullptr);
    content->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
    content->set_is_shown(true);
    return content;
  }

  HostedPopup CreateShownPopup(
      OmniboxPopupPresenterDelegate* presenter_delegate) {
    auto widget =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    auto* content_ptr =
        widget->SetContentsView(CreateContent(presenter_delegate));
    widget->Show();
    content_ptr->RequestFocus();
    return {std::move(widget), content_ptr};
  }

  std::unique_ptr<TestingProfile> profile_;
  TestLocationBar location_bar_;
  std::unique_ptr<OmniboxController> controller_;
  content::TestWebContentsFactory web_contents_factory_;
  raw_ptr<content::WebContents> web_contents_ = nullptr;
  std::unique_ptr<TestOmniboxPopupWebUIBaseContent> content_;
};

TEST_F(OmniboxPopupWebUIBaseContentTest, NullSizerSkipsBoundsSyncAndResize) {
  content_ = std::make_unique<TestOmniboxPopupWebUIBaseContent>(
      &location_bar_, controller_.get());
  content_->SetWebContents(web_contents_);

  content_->OnLocationBarBoundsChanged();
  content_->ResizeDueToAutoResize(web_contents_, gfx::Size(400, 300));
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(gfx::Size(400, 300), content_->GetPreferredSize({}));
}

TEST_F(OmniboxPopupWebUIBaseContentTest,
       OmniboxContextMenuIsEmptyMatchesMenuItems) {
  OmniboxPopupFileSelector file_selector(gfx::NativeWindow{});
  OmniboxContextMenu menu(/*parent_widget=*/nullptr, &file_selector,
                          web_contents_);
  EXPECT_TRUE(menu.IsEmpty());

  menu.controller_for_testing()->menu_model()->AddItem(1, u"Test item");
  EXPECT_FALSE(menu.IsEmpty());
}

TEST_F(OmniboxPopupWebUIBaseContentTest,
       OmniboxContextMenuRunMenuAtInvokesCloseCallbackWhenEmpty) {
  OmniboxPopupFileSelector file_selector(gfx::NativeWindow{});
  int close_count = 0;
  std::unique_ptr<OmniboxContextMenu> menu;
  menu = std::make_unique<OmniboxContextMenu>(
      /*parent_widget=*/nullptr, &file_selector, web_contents_,
      base::BindLambdaForTesting([&]() {
        ++close_count;
        menu.reset();
      }));

  menu->RunMenuAt(gfx::Point(), ui::mojom::MenuSourceType::kMouse);
  EXPECT_EQ(close_count, 1);
  EXPECT_EQ(menu, nullptr);
  EXPECT_EQ(views::MenuController::GetActiveInstance(), nullptr);
}

TEST_F(OmniboxPopupWebUIBaseContentTest,
       AdvanceFocusForwardIntoAnchoredBubble) {
  std::unique_ptr<views::Widget> browser_widget = CreateTopLevelWidget();
  views::View* contents = browser_widget->GetContentsView();
  // Place a focusable sibling before the location bar so traversal must move
  // forward rather than wrapping into the bubble.
  contents->AddChildView(CreateFocusableView());
  views::View* location_bar_view =
      contents->AddChildView(CreateFocusableView());
  views::View* anchor_view =
      contents->AddChildView(std::make_unique<views::View>());

  FakePresenterDelegate presenter_delegate(browser_widget.get(),
                                           location_bar_view);
  HostedPopup popup = CreateShownPopup(&presenter_delegate);
  AnchoredBubble bubble = CreateAnchoredBubble(anchor_view);
  ASSERT_NE(bubble.widget->GetFocusManager(),
            browser_widget->GetFocusManager());

  popup.content->AdvanceFocus(/*reverse=*/false);

  EXPECT_EQ(bubble.widget->GetFocusManager()->GetFocusedView(), bubble.button);
}

TEST_F(OmniboxPopupWebUIBaseContentTest,
       AdvanceFocusReverseIntoBubbleOnFocusableAnchor) {
  std::unique_ptr<views::Widget> browser_widget = CreateTopLevelWidget();
  views::View* contents = browser_widget->GetContentsView();
  views::View* anchor_view = contents->AddChildView(CreateFocusableView());
  views::View* location_bar_view =
      contents->AddChildView(CreateFocusableView());
  contents->AddChildView(CreateFocusableView());

  FakePresenterDelegate presenter_delegate(browser_widget.get(),
                                           location_bar_view);
  HostedPopup popup = CreateShownPopup(&presenter_delegate);
  AnchoredBubble bubble = CreateAnchoredBubble(anchor_view);

  popup.content->AdvanceFocus(/*reverse=*/true);

  EXPECT_EQ(bubble.widget->GetFocusManager()->GetFocusedView(), bubble.button);
}

TEST_F(OmniboxPopupWebUIBaseContentTest,
       AdvanceFocusHostedInLocationBarSkipsCoveredChildren) {
  std::unique_ptr<views::Widget> browser_widget = CreateTopLevelWidget();
  views::View* contents = browser_widget->GetContentsView();
  contents->AddChildView(CreateFocusableView());
  views::View* location_bar_view =
      contents->AddChildView(CreateFocusableView());
  views::View* after_location_bar =
      contents->AddChildView(CreateFocusableView());

  FakePresenterDelegate presenter_delegate(browser_widget.get(),
                                           location_bar_view);
  TestOmniboxPopupWebUIBaseContent* content =
      location_bar_view->AddChildView(CreateContent(&presenter_delegate));
  location_bar_view->AddChildView(CreateFocusableView());
  content->RequestFocus();

  content->AdvanceFocus(/*reverse=*/false);

  EXPECT_EQ(browser_widget->GetFocusManager()->GetFocusedView(),
            after_location_bar);

  location_bar_view->RemoveChildViewT(content);
}

TEST_F(OmniboxPopupWebUIBaseContentTest, AdvanceFocusIgnoredWhenUnfocused) {
  std::unique_ptr<views::Widget> browser_widget = CreateTopLevelWidget();
  views::View* contents = browser_widget->GetContentsView();
  views::View* location_bar_view =
      contents->AddChildView(CreateFocusableView());
  views::View* clicked_view = contents->AddChildView(CreateFocusableView());
  contents->AddChildView(CreateFocusableView());
  clicked_view->RequestFocus();
  ASSERT_EQ(browser_widget->GetFocusManager()->GetFocusedView(), clicked_view);

  FakePresenterDelegate presenter_delegate(browser_widget.get(),
                                           location_bar_view);
  TestOmniboxPopupWebUIBaseContent* content =
      location_bar_view->AddChildView(CreateContent(&presenter_delegate));

  content->AdvanceFocus(/*reverse=*/false);

  EXPECT_EQ(browser_widget->GetFocusManager()->GetFocusedView(), clicked_view);
  EXPECT_TRUE(content->IsShown());

  location_bar_view->RemoveChildViewT(content);
}

TEST_F(OmniboxPopupWebUIBaseContentTest,
       AdvanceFocusStaysInPopupWhenNothingOutsideLocationBarFocusable) {
  std::unique_ptr<views::Widget> browser_widget = CreateTopLevelWidget();
  views::View* location_bar_view =
      browser_widget->GetContentsView()->AddChildView(CreateFocusableView());

  FakePresenterDelegate presenter_delegate(browser_widget.get(),
                                           location_bar_view);
  HostedPopup popup = CreateShownPopup(&presenter_delegate);

  popup.content->AdvanceFocus(/*reverse=*/false);

  EXPECT_EQ(popup.widget->GetFocusManager()->GetFocusedView(), popup.content);
  EXPECT_EQ(browser_widget->GetFocusManager()->GetFocusedView(), nullptr);
  EXPECT_TRUE(popup.content->IsShown());
}

TEST_F(OmniboxPopupWebUIBaseContentTest,
       AdvanceFocusStaysInHostedContentWhenNothingOutsideLocationBarFocusable) {
  std::unique_ptr<views::Widget> browser_widget = CreateTopLevelWidget();
  views::View* location_bar_view =
      browser_widget->GetContentsView()->AddChildView(CreateFocusableView());

  FakePresenterDelegate presenter_delegate(browser_widget.get(),
                                           location_bar_view);
  TestOmniboxPopupWebUIBaseContent* content =
      location_bar_view->AddChildView(CreateContent(&presenter_delegate));
  content->RequestFocus();

  content->AdvanceFocus(/*reverse=*/true);

  EXPECT_EQ(browser_widget->GetFocusManager()->GetFocusedView(), content);
  EXPECT_TRUE(content->IsShown());

  location_bar_view->RemoveChildViewT(content);
}

TEST_F(OmniboxPopupWebUIBaseContentTest,
       AdvanceFocusStaysInPopupWhenTopLevelWidgetHasNoFocusableViews) {
  std::unique_ptr<views::Widget> browser_widget = CreateTopLevelWidget();
  std::unique_ptr<views::Widget> overlay_widget =
      CreateChildOverlayWidget(browser_widget.get());
  views::View* overlay_view = overlay_widget->GetContentsView();
  views::View* location_bar_view =
      overlay_view->AddChildView(CreateFocusableView());
  FakeParentFocusTraversable empty_parent_traversable(/*result=*/nullptr);
  overlay_widget->SetFocusTraversableParent(&empty_parent_traversable);
  overlay_widget->SetFocusTraversableParentView(overlay_view);

  FakePresenterDelegate presenter_delegate(overlay_widget.get(),
                                           location_bar_view);
  HostedPopup popup = CreateShownPopup(&presenter_delegate);

  popup.content->AdvanceFocus(/*reverse=*/true);

  EXPECT_EQ(popup.widget->GetFocusManager()->GetFocusedView(), popup.content);
  EXPECT_EQ(browser_widget->GetFocusManager()->GetFocusedView(), nullptr);
  EXPECT_TRUE(popup.content->IsShown());

  overlay_widget->SetFocusTraversableParent(nullptr);
  overlay_widget->SetFocusTraversableParentView(nullptr);
}

TEST_F(OmniboxPopupWebUIBaseContentTest,
       AdvanceFocusStaysInPopupWhenLocationBarWidgetIsNull) {
  views::View location_bar_view;
  FakePresenterDelegate presenter_delegate(/*location_bar_widget=*/nullptr,
                                           &location_bar_view);
  HostedPopup popup = CreateShownPopup(&presenter_delegate);

  popup.content->AdvanceFocus(/*reverse=*/false);

  EXPECT_EQ(popup.widget->GetFocusManager()->GetFocusedView(), popup.content);
  EXPECT_TRUE(popup.content->IsShown());
}

TEST_F(OmniboxPopupWebUIBaseContentTest,
       DirectFocusManagerAdvanceFocusStaysInPopupWidget) {
  std::unique_ptr<views::Widget> browser_widget = CreateTopLevelWidget();
  views::View* contents = browser_widget->GetContentsView();
  views::View* location_bar_view =
      contents->AddChildView(CreateFocusableView());
  contents->AddChildView(CreateFocusableView());

  FakePresenterDelegate presenter_delegate(browser_widget.get(),
                                           location_bar_view);
  HostedPopup popup = CreateShownPopup(&presenter_delegate);
  ASSERT_EQ(popup.widget->GetFocusManager()->GetFocusedView(), popup.content);

  // Direct `FocusManager::AdvanceFocus()` (e.g. `TakeFocus()` on unhandled Tab
  // in the AI Mode popup, which shares this base class and presenter delegate)
  // must not invoke the location-bar exit traversable.
  popup.widget->GetFocusManager()->AdvanceFocus(/*reverse=*/false);

  EXPECT_EQ(popup.widget->GetFocusManager()->GetFocusedView(), popup.content);
  EXPECT_EQ(browser_widget->GetFocusManager()->GetFocusedView(), nullptr);
}

TEST_F(OmniboxPopupWebUIBaseContentTest,
       AdvanceFocusChainsThroughLocationBarParentTraversable) {
  std::unique_ptr<views::Widget> browser_widget = CreateTopLevelWidget();
  std::unique_ptr<views::Widget> tab_overlay_widget =
      CreateChildOverlayWidget(browser_widget.get());
  views::View* tab_view = tab_overlay_widget->GetContentsView()->AddChildView(
      CreateFocusableView());
  std::unique_ptr<views::Widget> overlay_widget =
      CreateChildOverlayWidget(browser_widget.get());
  views::View* overlay_view = overlay_widget->GetContentsView();
  views::View* location_bar_view =
      overlay_view->AddChildView(CreateFocusableView());
  FakeParentFocusTraversable parent_traversable(tab_view);
  overlay_widget->SetFocusTraversableParent(&parent_traversable);
  overlay_widget->SetFocusTraversableParentView(overlay_view);

  FakePresenterDelegate presenter_delegate(overlay_widget.get(),
                                           location_bar_view);
  HostedPopup popup = CreateShownPopup(&presenter_delegate);

  popup.content->AdvanceFocus(/*reverse=*/true);

  EXPECT_EQ(parent_traversable.last_starting_view(), overlay_view);
  EXPECT_EQ(browser_widget->GetFocusManager()->GetFocusedView(), tab_view);

  overlay_widget->SetFocusTraversableParent(nullptr);
  overlay_widget->SetFocusTraversableParentView(nullptr);
}

TEST_F(OmniboxPopupWebUIBaseContentTest,
       AdvanceFocusWrapsToTopLevelWidgetFromChildOverlayWidget) {
  std::unique_ptr<views::Widget> browser_widget = CreateTopLevelWidget();
  views::View* web_contents_view =
      browser_widget->GetContentsView()->AddChildView(CreateFocusableView());
  std::unique_ptr<views::Widget> overlay_widget =
      CreateChildOverlayWidget(browser_widget.get());
  ASSERT_TRUE(overlay_widget->widget_delegate()->focus_traverses_out());
  views::View* overlay_view = overlay_widget->GetContentsView();
  views::View* location_bar_view =
      overlay_view->AddChildView(CreateFocusableView());
  FakeParentFocusTraversable empty_parent_traversable(/*result=*/nullptr);
  overlay_widget->SetFocusTraversableParent(&empty_parent_traversable);
  overlay_widget->SetFocusTraversableParentView(overlay_view);

  FakePresenterDelegate presenter_delegate(overlay_widget.get(),
                                           location_bar_view);
  HostedPopup popup = CreateShownPopup(&presenter_delegate);

  popup.content->AdvanceFocus(/*reverse=*/true);

  EXPECT_EQ(browser_widget->GetFocusManager()->GetFocusedView(),
            web_contents_view);

  overlay_widget->SetFocusTraversableParent(nullptr);
  overlay_widget->SetFocusTraversableParentView(nullptr);
}

}  // namespace

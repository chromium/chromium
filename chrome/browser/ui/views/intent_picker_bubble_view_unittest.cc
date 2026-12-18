// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/intent_picker_bubble_view.h"

#include <optional>
#include <string>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/apps/link_capturing/intent_picker_info.h"
#include "components/services/app_service/public/cpp/intent_util.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/test/event_generator.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/image/image.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_state.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/resources/grit/views_resources.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget_utils.h"
#include "ui/views/window/dialog_client_view.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/ash/experiences/arc/intent_helper/arc_intent_helper_package.h"
#endif

using AppInfo = apps::IntentPickerAppInfo;
using BubbleType = apps::IntentPickerBubbleType;
using content::WebContents;

class IntentPickerBubbleViewTest : public ChromeViewsTestBase {
 public:
  IntentPickerBubbleViewTest() = default;
  IntentPickerBubbleViewTest(const IntentPickerBubbleViewTest&) = delete;
  IntentPickerBubbleViewTest& operator=(const IntentPickerBubbleViewTest&) =
      delete;

 protected:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    anchor_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    anchor_view_ =
        anchor_widget_->SetContentsView(std::make_unique<views::View>());
    anchor_widget_->Show();
  }

  void TearDown() override {
    anchor_view_ = nullptr;
    anchor_widget_.reset();
    web_contents_.reset();
    ChromeViewsTestBase::TearDown();
  }

  ChromeViewsTestBase::WidgetAutoclosePtr CreateBubbleView(
      bool use_icons,
      bool show_stay_in_chrome,
      BubbleType bubble_type,
      const std::optional<url::Origin>& initiating_origin) {
    DCHECK(!app_info_.empty());

    if (use_icons) {
      FillAppListWithDummyIcons();
    }

    // We create |web_contents| since the Bubble UI has an Observer that
    // depends on this, otherwise it wouldn't work.
    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    content::WebContentsTester::For(web_contents_.get())
        ->NavigateAndCommit(GURL("http://www.google.com"));

    auto* widget = IntentPickerBubbleView::ShowBubble(
        views::BubbleAnchor(anchor_view_), /*highlighted_element=*/std::nullopt,
        bubble_type, web_contents_.get(), app_info_, show_stay_in_chrome,
        /*show_remember_selection=*/true, initiating_origin,
        base::BindOnce(&IntentPickerBubbleViewTest::OnBubbleClosed,
                       base::Unretained(this)));
    widget->Activate();
    event_generator_.reset();  // Mac only allows one EventGenerator at a time.
#if defined(USE_AURA)
    widget->GetNativeWindow()->Focus();
    event_generator_ = std::make_unique<ui::test::EventGenerator>(
        GetContext(), widget->GetNativeWindow());
#else
    event_generator_ = std::make_unique<ui::test::EventGenerator>(
        views::GetRootWindow(widget));
#endif
    return ChromeViewsTestBase::WidgetAutoclosePtr(widget);
  }

  // Add an app to the bubble opened by CreateBubbleView. Manually added apps
  // will appear before automatic placeholder apps.
  void AddApp(apps::PickerEntryType app_type,
              const std::string& launch_name,
              const std::string& title) {
    app_info_.emplace_back(app_type, ui::ImageModel(), launch_name, title);
  }

  void AddDefaultApps() {
    AddApp(apps::PickerEntryType::kArc, "package_1", "App 1");
    AddApp(apps::PickerEntryType::kArc, "package_2", "App 2");
  }

  void FillAppListWithDummyIcons() {
    ui::ResourceBundle& rb = ui::ResourceBundle::GetSharedInstance();
    ui::ImageModel dummy_icon_model =
        ui::ImageModel::FromImage(rb.GetImageNamed(IDR_CLOSE));
    for (auto& app : app_info_) {
      app.icon_model = dummy_icon_model;
    }
  }

  views::Button* GetButtonAtIndex(size_t index) {
    auto children =
        bubble()
            ->GetViewByID(IntentPickerBubbleView::ViewId::kItemContainer)
            ->children();
    CHECK_LT(index, children.size());
    return views::AsViewClass<views::Button>(children[index]);
  }

  views::LabelButton* GetLabelButtonAtIndex(size_t index) {
    CHECK_EQ(bubble()->bubble_type(), BubbleType::kExternalProtocol);
    return views::AsViewClass<views::LabelButton>(GetButtonAtIndex(index));
  }

  void ClickApp(size_t index) {
    event_generator().MoveMouseTo(
        GetButtonAtIndex(index)->GetBoundsInScreen().CenterPoint());
    event_generator().ClickLeftButton();
  }

  views::InkDropState GetInkDropState(size_t index) {
    return views::InkDrop::Get(GetButtonAtIndex(index))
        ->GetInkDrop()
        ->GetTargetInkDropState();
  }

  size_t GetScrollViewSize() {
    return bubble()
        ->GetViewByID(IntentPickerBubbleView::ViewId::kItemContainer)
        ->children()
        .size();
  }

  void OnBubbleClosed(const std::string& selected_app_launch_name,
                      apps::PickerEntryType entry_type,
                      apps::IntentPickerCloseReason close_reason,
                      bool should_persist) {
    last_selected_launch_name_ = selected_app_launch_name;
    last_close_reason_ = close_reason;
    last_selection_should_persist_ = should_persist;
  }

  IntentPickerBubbleView* bubble() {
    return IntentPickerBubbleView::intent_picker_bubble();
  }

  const std::vector<AppInfo>& app_info() { return app_info_; }

  ui::test::EventGenerator& event_generator() {
    return *event_generator_.get();
  }

  const std::string& last_selected_launch_name() {
    return last_selected_launch_name_;
  }

  apps::IntentPickerCloseReason last_close_reason() {
    return last_close_reason_;
  }

  bool last_selection_should_persist() {
    return last_selection_should_persist_;
  }

  content::WebContents* web_contents() { return web_contents_.get(); }

 private:
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  std::unique_ptr<views::Widget> anchor_widget_;
  std::unique_ptr<content::WebContents> web_contents_;
  raw_ptr<views::View, DanglingUntriaged> anchor_view_ = nullptr;
  std::vector<AppInfo> app_info_;
  std::unique_ptr<ui::test::EventGenerator> event_generator_;

  std::string last_selected_launch_name_;
  apps::IntentPickerCloseReason last_close_reason_;
  bool last_selection_should_persist_;
};

using IntentPickerBubbleViewListTest = IntentPickerBubbleViewTest;

// Verifies that we didn't set up an image for any LabelButton.
TEST_F(IntentPickerBubbleViewListTest, NullIcons) {
  AddDefaultApps();
  ChromeViewsTestBase::WidgetAutoclosePtr bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/true,
                       BubbleType::kExternalProtocol,
                       /*initiating_origin=*/std::nullopt);
  size_t size = GetScrollViewSize();
  for (size_t i = 0; i < size; ++i) {
    gfx::ImageSkia image =
        GetLabelButtonAtIndex(i)->GetImage(views::Button::STATE_NORMAL);
    EXPECT_TRUE(image.isNull()) << i;
  }
}

// Verifies that all the icons contain a non-null icon.
TEST_F(IntentPickerBubbleViewListTest, NonNullIcons) {
  AddDefaultApps();
  ChromeViewsTestBase::WidgetAutoclosePtr bubble_widget =
      CreateBubbleView(/*use_icons=*/true, /*show_stay_in_chrome=*/true,
                       BubbleType::kExternalProtocol,
                       /*initiating_origin=*/std::nullopt);
  size_t size = GetScrollViewSize();
  for (size_t i = 0; i < size; ++i) {
    gfx::ImageSkia image =
        GetLabelButtonAtIndex(i)->GetImage(views::Button::STATE_NORMAL);
    EXPECT_FALSE(image.isNull()) << i;
  }
}

// Verifies that the bubble contains as many rows as |app_info_| with one
// exception, if the Chrome package is present on the input list it won't be
// shown to the user on the picker UI, so there could be a difference
// represented by |chrome_package_repetitions|.
TEST_F(IntentPickerBubbleViewListTest, LabelsPtrVectorSize) {
  AddDefaultApps();
  ChromeViewsTestBase::WidgetAutoclosePtr bubble_widget =
      CreateBubbleView(/*use_icons=*/true, /*show_stay_in_chrome=*/true,
                       BubbleType::kExternalProtocol,
                       /*initiating_origin=*/std::nullopt);
  size_t size = app_info().size();

  EXPECT_EQ(size, GetScrollViewSize());
}

// Verifies that the first item is activated by default when creating a new
// bubble.
TEST_F(IntentPickerBubbleViewListTest, VerifyStartingInkDrop) {
  AddDefaultApps();
  ChromeViewsTestBase::WidgetAutoclosePtr bubble_widget =
      CreateBubbleView(/*use_icons=*/true, /*show_stay_in_chrome=*/true,
                       BubbleType::kExternalProtocol,
                       /*initiating_origin=*/std::nullopt);
  size_t size = GetScrollViewSize();
  EXPECT_EQ(GetInkDropState(0), views::InkDropState::ACTIVATED);
  for (size_t i = 1; i < size; ++i) {
    EXPECT_EQ(GetInkDropState(i), views::InkDropState::HIDDEN);
  }
}

// Press each button at a time and make sure it goes to ACTIVATED state,
// followed by HIDDEN state after selecting other button.
TEST_F(IntentPickerBubbleViewListTest, InkDropStateTransition) {
  AddDefaultApps();
  ChromeViewsTestBase::WidgetAutoclosePtr bubble_widget =
      CreateBubbleView(/*use_icons=*/true, /*show_stay_in_chrome=*/true,
                       BubbleType::kExternalProtocol,
                       /*initiating_origin=*/std::nullopt);
  size_t size = GetScrollViewSize();
  for (size_t i = 0; i < size; ++i) {
    ClickApp((i + 1) % size);
    EXPECT_EQ(GetInkDropState(i), views::InkDropState::HIDDEN);
    EXPECT_EQ(GetInkDropState((i + 1) % size), views::InkDropState::ACTIVATED);
  }
}

// Arbitrary press a button twice, check that the InkDropState remains the same.
TEST_F(IntentPickerBubbleViewListTest, PressButtonTwice) {
  AddDefaultApps();
  ChromeViewsTestBase::WidgetAutoclosePtr bubble_widget =
      CreateBubbleView(/*use_icons=*/true, /*show_stay_in_chrome=*/true,
                       BubbleType::kExternalProtocol,
                       /*initiating_origin=*/std::nullopt);
  EXPECT_EQ(GetInkDropState(1), views::InkDropState::HIDDEN);
  ClickApp(1);
  EXPECT_EQ(GetInkDropState(1), views::InkDropState::ACTIVATED);
  // Move mouse to prevent the mouse events being interpreted as a double-click.
  event_generator().MoveMouseBy(10, 0);
  event_generator().ClickLeftButton();
  EXPECT_EQ(GetInkDropState(1), views::InkDropState::ACTIVATED);
}

// Check that the correct window title is shown.
TEST_F(IntentPickerBubbleViewListTest, WindowTitle) {
  AddDefaultApps();
  ChromeViewsTestBase::WidgetAutoclosePtr bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kExternalProtocol,
                       /*initiating_origin=*/std::nullopt);
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_INTENT_PICKER_BUBBLE_VIEW_OPEN_WITH),
            bubble()->GetWindowTitle());
}

// Check that the correct button labels are used.
TEST_F(IntentPickerBubbleViewListTest, ButtonLabels) {
  AddDefaultApps();
  ChromeViewsTestBase::WidgetAutoclosePtr bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kExternalProtocol,
                       /*initiating_origin=*/std::nullopt);
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_INTENT_PICKER_BUBBLE_VIEW_OPEN),
            bubble()->GetDialogButtonLabel(ui::mojom::DialogButton::kOk));
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_INTENT_PICKER_BUBBLE_VIEW_STAY_IN_CHROME),
      bubble()->GetDialogButtonLabel(ui::mojom::DialogButton::kCancel));
}

TEST_F(IntentPickerBubbleViewListTest, InitiatingOriginView) {
  AddDefaultApps();
  ChromeViewsTestBase::WidgetAutoclosePtr bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kExternalProtocol,
                       /*initiating_origin=*/std::nullopt);
  const size_t children_without_origin = bubble()->children().size();

  bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kExternalProtocol,
                       url::Origin::Create(GURL("https://example.com")));
  const size_t children_with_origin = bubble()->children().size();
  EXPECT_EQ(children_without_origin + 1, children_with_origin);

  // Even when the initiating origin matches the tab's last committed origin,
  // kExternalProtocol must still render the initiating origin label.
  bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kExternalProtocol,
                       url::Origin::Create(GURL("http://www.google.com")));
  const size_t children_with_same_origin = bubble()->children().size();
  EXPECT_EQ(children_without_origin + 1, children_with_same_origin);

  // Opaque initiating origins must not render a blank "From " label.
  bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kExternalProtocol, url::Origin());
  EXPECT_EQ(children_without_origin, bubble()->children().size());

  // Non-external-protocol bubbles still suppress the label when same-origin.
  bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);
  const size_t link_capturing_without_origin = bubble()->children().size();
  bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       url::Origin::Create(GURL("http://www.google.com")));
  EXPECT_EQ(link_capturing_without_origin, bubble()->children().size());
}

using IntentPickerBubbleViewLayoutTest = IntentPickerBubbleViewTest;

TEST_F(IntentPickerBubbleViewLayoutTest, RememberCheckbox) {
  AddApp(apps::PickerEntryType::kDevice, "device_id", "Android Phone");
  AddApp(apps::PickerEntryType::kWeb, "web_app_id", "Web App");
  AddApp(apps::PickerEntryType::kArc, "arc_app_id", "Arc App");

  auto bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);

  auto* checkbox = views::AsViewClass<views::Checkbox>(
      bubble()->GetViewByID(IntentPickerBubbleView::ViewId::kRememberCheckbox));

  // kDevice entries should not allow persistence.
  ClickApp(0);
  ASSERT_FALSE(checkbox->GetEnabled());

  // kWeb entries should allow persistence on CrOS. The checkbox does not pop up
  // on non-ChromeOS platforms, and persistence results in a no-op behavior.
  ClickApp(1);
  ASSERT_TRUE(checkbox->GetEnabled());

  // Other app types can be persisted.
  ClickApp(2);
  ASSERT_TRUE(checkbox->GetEnabled());
}

TEST_F(IntentPickerBubbleViewLayoutTest, AcceptDialog) {
  AddApp(apps::PickerEntryType::kWeb, "web_app_id_1", "Web App");
  AddApp(apps::PickerEntryType::kWeb, "web_app_id_2", "Web App");
  auto bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);

  ClickApp(1);
  bubble()->AcceptDialog();

  EXPECT_EQ(last_selected_launch_name(), "web_app_id_2");
  EXPECT_FALSE(last_selection_should_persist());
  EXPECT_EQ(last_close_reason(), apps::IntentPickerCloseReason::OPEN_APP);
}

TEST_F(IntentPickerBubbleViewLayoutTest, AcceptDialogWithRememberSelection) {
  AddApp(apps::PickerEntryType::kArc, "arc_app_id", "ARC App");
  auto bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/true,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);

  ClickApp(0);

  auto* checkbox = views::AsViewClass<views::Checkbox>(
      bubble()->GetViewByID(IntentPickerBubbleView::ViewId::kRememberCheckbox));
  checkbox->SetChecked(true);

  bubble()->AcceptDialog();

  EXPECT_EQ(last_selected_launch_name(), "arc_app_id");
  EXPECT_TRUE(last_selection_should_persist());
  EXPECT_EQ(last_close_reason(), apps::IntentPickerCloseReason::OPEN_APP);
}

TEST_F(IntentPickerBubbleViewLayoutTest, CancelDialog) {
  AddApp(apps::PickerEntryType::kWeb, "web_app_id_1", "Web App");
  AddApp(apps::PickerEntryType::kWeb, "web_app_id_2", "Web App");
  auto bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/true,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);

  ClickApp(1);
  bubble()->CancelDialog();

  EXPECT_EQ(last_selected_launch_name(), apps_util::kUseBrowserForLink);
  EXPECT_FALSE(last_selection_should_persist());
  EXPECT_EQ(last_close_reason(), apps::IntentPickerCloseReason::STAY_IN_CHROME);
}

TEST_F(IntentPickerBubbleViewLayoutTest, CloseDialog) {
  AddApp(apps::PickerEntryType::kWeb, "web_app_id_1", "Web App");
  auto bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);

  bubble()->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kLostFocus);

  ASSERT_EQ(last_close_reason(),
            apps::IntentPickerCloseReason::DIALOG_DEACTIVATED);
}

// TODO(crbug.com/40843230): Fix flakiness on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_KeyboardNavigation DISABLED_KeyboardNavigation
#else
#define MAYBE_KeyboardNavigation KeyboardNavigation
#endif
TEST_F(IntentPickerBubbleViewLayoutTest, MAYBE_KeyboardNavigation) {
  AddDefaultApps();
  auto bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);

  ClickApp(0);
  GetButtonAtIndex(0)->RequestFocus();

  event_generator().PressAndReleaseKey(ui::VKEY_DOWN);
  EXPECT_EQ(bubble()->GetSelectedIndex(), 1u);
  event_generator().PressAndReleaseKey(ui::VKEY_LEFT);
  EXPECT_EQ(bubble()->GetSelectedIndex(), 0u);
  // Pressing up/left from the first item should wrap around to the last item.
  event_generator().PressAndReleaseKey(ui::VKEY_UP);
  EXPECT_EQ(bubble()->GetSelectedIndex(),
            bubble()->app_info_for_testing().size() - 1);
  // Pressing down/right from the last item should wrap around to the first
  // item.
  event_generator().PressAndReleaseKey(ui::VKEY_RIGHT);
  EXPECT_EQ(bubble()->GetSelectedIndex(), 0u);
}

TEST_F(IntentPickerBubbleViewLayoutTest, DoubleClickToAccept) {
  AddApp(apps::PickerEntryType::kWeb, "web_app_id", "Web App");
  auto bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);

  // Bypass input protection cooldown.
  bubble()->GetDialogClientView()->ResetViewShownTimeStampForTesting();

  views::test::ButtonTestApi button(GetButtonAtIndex(0));

  button.NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::PointF(),
                                    gfx::PointF(), ui::EventTimeForNow(),
                                    ui::EF_NONE, ui::EF_NONE));
  button.NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::PointF(),
                                    gfx::PointF(), ui::EventTimeForNow(),
                                    ui::EF_IS_DOUBLE_CLICK, ui::EF_NONE));

  EXPECT_EQ(last_selected_launch_name(), "web_app_id");
  EXPECT_EQ(last_close_reason(), apps::IntentPickerCloseReason::OPEN_APP);
}

TEST_F(IntentPickerBubbleViewLayoutTest,
       DoubleClickBlockedDuringInputProtection) {
  AddApp(apps::PickerEntryType::kWeb, "web_app_id", "Web App");
  auto bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);

  views::test::ButtonTestApi button(GetButtonAtIndex(0));

  // Double-click immediately upon bubble appearance (within protection window).
  button.NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::PointF(),
                                    gfx::PointF(), ui::EventTimeForNow(),
                                    ui::EF_NONE, ui::EF_NONE));
  button.NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::PointF(),
                                    gfx::PointF(), ui::EventTimeForNow(),
                                    ui::EF_IS_DOUBLE_CLICK, ui::EF_NONE));

  EXPECT_FALSE(bubble_widget->IsClosed());
  EXPECT_EQ(bubble()->GetSelectedIndex(), 0u);
  EXPECT_TRUE(last_selected_launch_name().empty());

  // Reset cooldown and verify double-click now succeeds.
  bubble()->GetDialogClientView()->ResetViewShownTimeStampForTesting();

  button.NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::PointF(),
                                    gfx::PointF(), ui::EventTimeForNow(),
                                    ui::EF_NONE, ui::EF_NONE));
  button.NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::PointF(),
                                    gfx::PointF(), ui::EventTimeForNow(),
                                    ui::EF_IS_DOUBLE_CLICK, ui::EF_NONE));

  EXPECT_EQ(last_selected_launch_name(), "web_app_id");
  EXPECT_EQ(last_close_reason(), apps::IntentPickerCloseReason::OPEN_APP);
}

// Check that a non nullptr WebContents() has been created and observed.
TEST_F(IntentPickerBubbleViewLayoutTest, WebContentsTiedToBubble) {
  AddDefaultApps();
  ChromeViewsTestBase::WidgetAutoclosePtr bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);
  EXPECT_TRUE(bubble()->web_contents());

  bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/true,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);
  EXPECT_TRUE(bubble()->web_contents());
}

using IntentPickerBubbleViewGridLayoutTest = IntentPickerBubbleViewTest;

TEST_F(IntentPickerBubbleViewGridLayoutTest, DefaultSelectionOneApp) {
  AddApp(apps::PickerEntryType::kWeb, "web_app_id", "Web App");
  auto bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);

  ASSERT_EQ(bubble()->GetSelectedIndex(), 0u);
}

TEST_F(IntentPickerBubbleViewGridLayoutTest, AccessibilityCheckedStateChange) {
  ui::AXNodeData data;
  AddApp(apps::PickerEntryType::kWeb, "web_app_id", "Web App");
  auto bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);
  // In case of 1 app, 1st view will be selected
  bubble()->SelectDefaultItem();
  auto* view = GetButtonAtIndex(0);
  view->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetCheckedState(), ax::mojom::CheckedState::kTrue);

  AddApp(apps::PickerEntryType::kWeb, "web_app_id", "Web App");
  bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);

  data = ui::AXNodeData();
  view = GetButtonAtIndex(1);
  view->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetCheckedState(), ax::mojom::CheckedState::kFalse);
}

TEST_F(IntentPickerBubbleViewGridLayoutTest, DefaultSelectionTwoApps) {
  AddApp(apps::PickerEntryType::kWeb, "web_app_id_1", "Web App");
  AddApp(apps::PickerEntryType::kWeb, "web_app_id_2", "Web App");

  auto bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);

  ASSERT_FALSE(bubble()->GetSelectedIndex().has_value());
}

// TODO(crbug.com/40843230): Fix flakiness on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_OpenWithReturnKey DISABLED_OpenWithReturnKey
#else
#define MAYBE_OpenWithReturnKey OpenWithReturnKey
#endif
TEST_F(IntentPickerBubbleViewGridLayoutTest, MAYBE_OpenWithReturnKey) {
  AddDefaultApps();
  auto bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);

  GetButtonAtIndex(0)->RequestFocus();
  EXPECT_TRUE(GetButtonAtIndex(0)->HasFocus());

  bubble()->ResetViewShownTimeStampForTesting();

  event_generator().PressKey(ui::VKEY_RETURN, ui::EF_NONE);

  EXPECT_EQ(last_close_reason(), apps::IntentPickerCloseReason::OPEN_APP);
}

// TODO(crbug.com/40843230): Fix flakiness on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_OpenWithReturnKeyBlockedByInputProtection \
  DISABLED_OpenWithReturnKeyBlockedByInputProtection
#else
#define MAYBE_OpenWithReturnKeyBlockedByInputProtection \
  OpenWithReturnKeyBlockedByInputProtection
#endif
TEST_F(IntentPickerBubbleViewGridLayoutTest,
       MAYBE_OpenWithReturnKeyBlockedByInputProtection) {
  AddDefaultApps();
  auto bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);

  GetButtonAtIndex(0)->RequestFocus();
  EXPECT_TRUE(GetButtonAtIndex(0)->HasFocus());

  // Without resetting the input protection timestamp, the key event should be
  // blocked by input protection and the bubble remains open.
  event_generator().PressKey(ui::VKEY_RETURN, ui::EF_NONE);
  EXPECT_FALSE(bubble_widget->IsClosed());
  EXPECT_TRUE(last_selected_launch_name().empty());

  // Resetting the timestamp disables the input protection window, allowing
  // subsequent input to accept the dialog.
  bubble()->ResetViewShownTimeStampForTesting();
  event_generator().PressKey(ui::VKEY_RETURN, ui::EF_NONE);

  EXPECT_EQ(last_close_reason(), apps::IntentPickerCloseReason::OPEN_APP);
}

TEST_F(IntentPickerBubbleViewGridLayoutTest, WindowTitle) {
  AddDefaultApps();
  ChromeViewsTestBase::WidgetAutoclosePtr bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_INTENT_PICKER_BUBBLE_VIEW_OPEN_IN_APP),
      bubble()->GetWindowTitle());
}

TEST_F(IntentPickerBubbleViewGridLayoutTest, ButtonLabels) {
  AddDefaultApps();
  ChromeViewsTestBase::WidgetAutoclosePtr bubble_widget =
      CreateBubbleView(/*use_icons=*/false, /*show_stay_in_chrome=*/false,
                       BubbleType::kLinkCapturing,
                       /*initiating_origin=*/std::nullopt);
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_INTENT_PICKER_BUBBLE_VIEW_OPEN),
            bubble()->GetDialogButtonLabel(ui::mojom::DialogButton::kOk));
}

TEST_F(IntentPickerBubbleViewTest,
       ExternalProtocolBubbleClosedOnCrossOriginNavigation) {
  AddDefaultApps();
  auto bubble_widget = CreateBubbleView(
      /*use_icons=*/false, /*show_stay_in_chrome=*/false,
      BubbleType::kExternalProtocol,
      url::Origin::Create(GURL("http://www.google.com")));

  EXPECT_FALSE(bubble_widget->IsClosed());

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://trusted.example/"));

  EXPECT_TRUE(bubble_widget->IsClosed());
  EXPECT_EQ(last_close_reason(),
            apps::IntentPickerCloseReason::DIALOG_DEACTIVATED);
}

TEST_F(IntentPickerBubbleViewTest,
       ExternalProtocolBubbleStaysOpenOnSameOriginNavigation) {
  AddDefaultApps();
  auto bubble_widget = CreateBubbleView(
      /*use_icons=*/false, /*show_stay_in_chrome=*/false,
      BubbleType::kExternalProtocol,
      url::Origin::Create(GURL("http://www.google.com")));

  ASSERT_FALSE(bubble_widget->IsClosed());

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("http://www.google.com/other"));

  EXPECT_FALSE(bubble_widget->IsClosed());
  EXPECT_EQ(IntentPickerBubbleView::intent_picker_bubble(), bubble());
}

TEST_F(IntentPickerBubbleViewTest,
       LinkCapturingBubbleStaysOpenOnCrossOriginNavigation) {
  AddDefaultApps();
  auto bubble_widget = CreateBubbleView(
      /*use_icons=*/false, /*show_stay_in_chrome=*/false,
      BubbleType::kLinkCapturing, /*initiating_origin=*/std::nullopt);

  ASSERT_FALSE(bubble_widget->IsClosed());

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://other.example/"));

  EXPECT_FALSE(bubble_widget->IsClosed());
}

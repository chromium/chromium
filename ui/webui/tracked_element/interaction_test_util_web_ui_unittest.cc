// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/webui/tracked_element/interaction_test_util_web_ui.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_client.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_client_initializer.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/test_web_ui.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/interaction_test_util.h"
#include "ui/webui/resources/js/tracked_element/tracked_element.mojom-forward.h"
#include "ui/webui/resources/js/tracked_element/tracked_element.mojom.h"
#include "ui/webui/tracked_element/tracked_element_handler.h"
#include "ui/webui/tracked_element/tracked_element_web_ui.h"

#if !BUILDFLAG(IS_ANDROID)
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_delegate.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_types.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_MAC)
#include "ui/views/controls/menu/menu_cocoa_watcher_mac.h"
#endif
#endif

namespace ui {

namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestElementIdentifier);

class MockTrackedElementManager
    : public tracked_element::mojom::TrackedElementManager {
 public:
  explicit MockTrackedElementManager(
      mojo::PendingReceiver<tracked_element::mojom::TrackedElementManager>
          pending_receiver) {
    receiver_.Bind(std::move(pending_receiver));
  }

  void OnElementHighlightChanged(
      tracked_element::mojom::TrackedElementIdentifierPtr id,
      bool highlighted) override {}

  void OnElementAnchoredDialogChanged(
      tracked_element::mojom::TrackedElementIdentifierPtr id,
      bool has_anchored_dialog) override {}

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

  const std::vector<std::string>& interaction_events() const {
    return interaction_events_;
  }

 private:
  mojo::Receiver<tracked_element::mojom::TrackedElementManager> receiver_{this};
  std::vector<std::string> interaction_events_;
};

}  // namespace

class InteractionTestUtilSimulatorWebUITest
    : public content::RenderViewHostTestHarness {
 public:
  InteractionTestUtilSimulatorWebUITest() = default;
  ~InteractionTestUtilSimulatorWebUITest() override = default;

  void SetUp() override {
    content::SetBrowserClientForTesting(&test_browser_client_);
    content::RenderViewHostTestHarness::SetUp();

    mojo::PendingRemote<tracked_element::mojom::TrackedElementHandler> remote;
    handler_ = std::make_unique<TrackedElementHandler>(
        web_contents(),
        ui::ElementContext::CreateFakeContextForTesting(web_contents()),
        std::vector<ui::ElementIdentifier>{kTestElementIdentifier});
    handler_->BindInterface(remote.InitWithNewPipeAndPassReceiver());
    tracked_element_handler_remote_.Bind(std::move(remote));

    mojo::Remote<tracked_element::mojom::TrackedElementManager> manager_remote;
    manager_ = std::make_unique<MockTrackedElementManager>(
        manager_remote.BindNewPipeAndPassReceiver());
    tracked_element_handler_remote_->SetManager(manager_remote.Unbind());

    // Make the element visible.
    tracked_element_handler_remote_->TrackedElementVisibilityChanged(
        tracked_element::mojom::TrackedElementIdentifier::New(
            kTestElementIdentifier.GetName(), "1"),
        true, gfx::RectF(0, 0, 10, 10));
    tracked_element_handler_remote_.FlushForTesting();

    simulator_ = std::make_unique<InteractionTestUtilSimulatorWebUI>();
  }

  void TearDown() override {
    simulator_.reset();
    manager_.reset();
    tracked_element_handler_remote_.reset();
    handler_.reset();
    content::RenderViewHostTestHarness::TearDown();
  }

 protected:
  TrackedElementWebUI* GetElement() {
    auto* const element =
        ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
            kTestElementIdentifier);
    return element ? element->AsA<TrackedElementWebUI>() : nullptr;
  }

  content::ContentBrowserClient test_browser_client_;
  std::unique_ptr<TrackedElementHandler> handler_;
  mojo::Remote<tracked_element::mojom::TrackedElementHandler>
      tracked_element_handler_remote_;
  std::unique_ptr<MockTrackedElementManager> manager_;
  std::unique_ptr<InteractionTestUtilSimulatorWebUI> simulator_;
};

TEST_F(InteractionTestUtilSimulatorWebUITest, PressButton) {
  auto* const element = GetElement();
  ASSERT_TRUE(element);
  EXPECT_EQ(ui::test::ActionResult::kSucceeded,
            simulator_->PressButton(
                element, ui::test::InteractionTestUtil::InputType::kDontCare));
  EXPECT_THAT(
      manager_->interaction_events(),
      testing::ElementsAre(base::StringPrintf(
          "Click:%s:%d", kTestElementIdentifier.GetName().c_str(),
          static_cast<int>(tracked_element::mojom::InputType::kDontCare))));

  EXPECT_EQ(ui::test::ActionResult::kSucceeded,
            simulator_->PressButton(
                element, ui::test::InteractionTestUtil::InputType::kKeyboard));
  EXPECT_THAT(
      manager_->interaction_events(),
      testing::ElementsAre(
          base::StringPrintf(
              "Click:%s:%d", kTestElementIdentifier.GetName().c_str(),
              static_cast<int>(tracked_element::mojom::InputType::kDontCare)),
          base::StringPrintf(
              "Click:%s:%d", kTestElementIdentifier.GetName().c_str(),
              static_cast<int>(tracked_element::mojom::InputType::kKeyboard))));
}

TEST_F(InteractionTestUtilSimulatorWebUITest, SelectMenuItem) {
  auto* const element = GetElement();
  ASSERT_TRUE(element);
  EXPECT_EQ(ui::test::ActionResult::kSucceeded,
            simulator_->SelectMenuItem(
                element, ui::test::InteractionTestUtil::InputType::kDontCare));
  EXPECT_THAT(
      manager_->interaction_events(),
      testing::ElementsAre(base::StringPrintf(
          "Click:%s:%d", kTestElementIdentifier.GetName().c_str(),
          static_cast<int>(tracked_element::mojom::InputType::kDontCare))));
}

TEST_F(InteractionTestUtilSimulatorWebUITest, DoDefaultAction) {
  auto* const element = GetElement();
  ASSERT_TRUE(element);
  EXPECT_EQ(ui::test::ActionResult::kSucceeded,
            simulator_->DoDefaultAction(
                element, ui::test::InteractionTestUtil::InputType::kDontCare));
  EXPECT_THAT(
      manager_->interaction_events(),
      testing::ElementsAre(base::StringPrintf(
          "Click:%s:%d", kTestElementIdentifier.GetName().c_str(),
          static_cast<int>(tracked_element::mojom::InputType::kDontCare))));
}

TEST_F(InteractionTestUtilSimulatorWebUITest, SelectTab) {
  auto* const element = GetElement();
  ASSERT_TRUE(element);
  EXPECT_EQ(ui::test::ActionResult::kSucceeded,
            simulator_->SelectTab(
                element, 2, ui::test::InteractionTestUtil::InputType::kDontCare,
                std::nullopt));
  EXPECT_THAT(manager_->interaction_events(),
              testing::ElementsAre(
                  "SelectTab:" + kTestElementIdentifier.GetName() + ":2"));
}

TEST_F(InteractionTestUtilSimulatorWebUITest, SelectDropdownItem) {
  auto* const element = GetElement();
  ASSERT_TRUE(element);
  EXPECT_EQ(
      ui::test::ActionResult::kSucceeded,
      simulator_->SelectDropdownItem(
          element, 1, ui::test::InteractionTestUtil::InputType::kDontCare));
  EXPECT_THAT(manager_->interaction_events(),
              testing::ElementsAre("SelectDropdownItem:" +
                                   kTestElementIdentifier.GetName() + ":1"));
}

TEST_F(InteractionTestUtilSimulatorWebUITest, EnterText) {
  auto* const element = GetElement();
  ASSERT_TRUE(element);
  EXPECT_EQ(ui::test::ActionResult::kSucceeded,
            simulator_->EnterText(
                element, u"hello",
                ui::test::InteractionTestUtil::TextEntryMode::kAppend));
  EXPECT_THAT(
      manager_->interaction_events(),
      testing::ElementsAre("EnterText:" + kTestElementIdentifier.GetName() +
                           ":hello:2"));
}

TEST_F(InteractionTestUtilSimulatorWebUITest, FocusElement) {
  auto* const element = GetElement();
  ASSERT_TRUE(element);
  EXPECT_EQ(ui::test::ActionResult::kSucceeded,
            simulator_->FocusElement(element));
  EXPECT_THAT(
      manager_->interaction_events(),
      testing::ElementsAre("Focus:" + kTestElementIdentifier.GetName()));
}

TEST_F(InteractionTestUtilSimulatorWebUITest, Confirm) {
  auto* const element = GetElement();
  ASSERT_TRUE(element);
  EXPECT_EQ(ui::test::ActionResult::kSucceeded, simulator_->Confirm(element));
  EXPECT_THAT(
      manager_->interaction_events(),
      testing::ElementsAre("Confirm:" + kTestElementIdentifier.GetName()));
}

#if !BUILDFLAG(IS_ANDROID)
class InteractionTestUtilSimulatorWebUIWidgetTest
    : public views::test::WidgetTest {
 public:
  InteractionTestUtilSimulatorWebUIWidgetTest()
      : views::test::WidgetTest(std::unique_ptr<base::test::TaskEnvironment>(
            std::make_unique<content::BrowserTaskEnvironment>())) {}
  ~InteractionTestUtilSimulatorWebUIWidgetTest() override = default;

  void SetUp() override {
    scoped_browser_client_.emplace(&test_browser_client_);
    rvh_enabler_ = std::make_unique<content::RenderViewHostTestEnabler>();
    views::test::WidgetTest::SetUp();

#if BUILDFLAG(IS_MAC)
    // Ignore app/window activation notifications during tests so macOS
    // notifications from concurrent test processes or widget activation don't
    // flakily cancel the active menu.
    views::MenuCocoaWatcherMac::SetNotificationFilterForTesting(
        views::MacNotificationFilter::IgnoreAllNotifications);
#endif

    browser_context_ = std::make_unique<content::TestBrowserContext>();
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        browser_context_.get(), nullptr);

    mojo::PendingRemote<tracked_element::mojom::TrackedElementHandler> remote;
    handler_ = std::make_unique<TrackedElementHandler>(
        web_contents_.get(),
        ui::ElementContext::CreateFakeContextForTesting(web_contents_.get()),
        std::vector<ui::ElementIdentifier>{kTestElementIdentifier});
    handler_->BindInterface(remote.InitWithNewPipeAndPassReceiver());
    tracked_element_handler_remote_.Bind(std::move(remote));

    mojo::Remote<tracked_element::mojom::TrackedElementManager> manager_remote;
    manager_ = std::make_unique<MockTrackedElementManager>(
        manager_remote.BindNewPipeAndPassReceiver());
    tracked_element_handler_remote_->SetManager(manager_remote.Unbind());

    tracked_element_handler_remote_->TrackedElementVisibilityChanged(
        tracked_element::mojom::TrackedElementIdentifier::New(
            kTestElementIdentifier.GetName(), "1"),
        true, gfx::RectF(0, 0, 10, 10));
    tracked_element_handler_remote_.FlushForTesting();

    simulator_ = std::make_unique<InteractionTestUtilSimulatorWebUI>();
  }

  void TearDown() override {
    simulator_.reset();
    manager_.reset();
    tracked_element_handler_remote_.reset();
    handler_.reset();
    web_contents_.reset();
    browser_context_.reset();
    rvh_enabler_.reset();
#if BUILDFLAG(IS_MAC)
    views::MenuCocoaWatcherMac::SetNotificationFilterForTesting(
        views::MacNotificationFilter::DontIgnoreNotifications);
#endif
    views::test::WidgetTest::TearDown();
    scoped_browser_client_.reset();
  }

 protected:
  TrackedElementWebUI* GetElement() {
    auto* const element =
        ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
            kTestElementIdentifier);
    return element ? element->AsA<TrackedElementWebUI>() : nullptr;
  }

  content::ContentBrowserClient test_browser_client_;
  std::optional<content::ScopedContentBrowserClientSetting>
      scoped_browser_client_;
  std::unique_ptr<content::RenderViewHostTestEnabler> rvh_enabler_;
  std::unique_ptr<content::BrowserContext> browser_context_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<TrackedElementHandler> handler_;
  mojo::Remote<tracked_element::mojom::TrackedElementHandler>
      tracked_element_handler_remote_;
  std::unique_ptr<MockTrackedElementManager> manager_;
  std::unique_ptr<InteractionTestUtilSimulatorWebUI> simulator_;
};

TEST_F(InteractionTestUtilSimulatorWebUIWidgetTest,
       PressButtonCancelsActiveMenuControllerForPointerInput) {
  auto* const element = GetElement();
  ASSERT_TRUE(element);

  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params =
      CreateParams(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                   views::Widget::InitParams::TYPE_WINDOW);
  widget->Init(std::move(params));
  widget->Show();

  views::MenuDelegate menu_delegate;
  auto root = std::make_unique<views::MenuItemView>(&menu_delegate);
  root->AppendMenuItem(1, u"Item 1");
  auto menu_runner = std::make_unique<views::MenuRunner>(
      std::move(root), views::MenuRunner::NO_FLAGS);
  menu_runner->RunMenuAt(
      widget.get(), /*button_controller=*/nullptr, gfx::Rect(0, 0, 100, 100),
      views::MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kMouse);
  ASSERT_TRUE(menu_runner->IsRunning());
  ASSERT_NE(nullptr, views::MenuController::GetActiveInstance());

  // Keyboard input should leave the active menu open.
  EXPECT_EQ(ui::test::ActionResult::kSucceeded,
            simulator_->PressButton(
                element, ui::test::InteractionTestUtil::InputType::kKeyboard));
  EXPECT_TRUE(menu_runner->IsRunning());
  EXPECT_NE(nullptr, views::MenuController::GetActiveInstance());

  // Pointer input should cancel the active menu.
  EXPECT_EQ(ui::test::ActionResult::kSucceeded,
            simulator_->PressButton(
                element, ui::test::InteractionTestUtil::InputType::kMouse));
  EXPECT_FALSE(menu_runner->IsRunning());
  EXPECT_EQ(nullptr, views::MenuController::GetActiveInstance());

  menu_runner.reset();
  widget->CloseNow();
}
#endif

}  // namespace ui

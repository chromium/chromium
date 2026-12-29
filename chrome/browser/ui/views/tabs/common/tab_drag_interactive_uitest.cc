// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "base/functional/bind.h"
#include "base/i18n/base_i18n_switches.h"
#include "base/numerics/safe_conversions.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/base_tab_strip_region_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/vertical_tab_strip_region_view.h"
#include "chrome/browser/ui/views/tabs/common/pinned_tab_container_view.h"
#include "chrome/browser/ui/views/tabs/common/root_tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_header_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_highlight_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_line_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_style.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/common/unpinned_tab_container_view.h"
#include "chrome/browser/ui/views/tabs/dragging/tab_drag_controller.h"
#include "chrome/browser/ui/views/test/tab_strip_browser_test_mixin.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/web_applications/model/display_override.h"
#include "chrome/browser/web_applications/test/os_integration_test_override_impl.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/state_observer.h"
#include "ui/base/models/list_selection_model.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/base/test/ui_controls.h"
#include "ui/display/screen.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/gesture_event_details.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/interaction/interactive_views_test.h"
#include "ui/views/interaction/mouse/interaction_test_util_mouse.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget_utils.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if defined(USE_AURA)
#include "ui/aura/env.h"
#endif

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace {

enum class DragPosition { kAbove, kBelow };

using URL = std::string_view;
using TabGroupURLs = std::vector<URL>;
using URLs = std::vector<std::variant<URL, TabGroupURLs>>;
using PinnedURLs = std::vector<URL>;

int TabSelectModifier() {
#if BUILDFLAG(IS_MAC)
  return ui_controls::kCommand;
#elif BUILDFLAG(IS_CHROMEOS)
  return ui_controls::kShift;
#else
  return ui_controls::kControl;
#endif
}

// Returns a collection of URLs that correspond to the order of tabs.
// Tab groups are added to a vector nested within the collection.
// E.g., {A, {B, C}, D}
base::RepeatingCallback<URLs()> GetTabOrder(TabStripModel* model) {
  return base::BindRepeating(
      [](TabStripModel* model) {
        URLs urls;
        std::optional<tab_groups::TabGroupId> current_group_id;
        for (auto i = 0; i < model->count(); ++i) {
          tabs::TabInterface* tab = model->GetTabAtIndex(i);
          URL url = tab->GetContents()->GetURL().spec();
          auto group_id = tab->GetGroup();
          if (group_id.has_value()) {
            if (group_id == current_group_id) {
              std::get<TabGroupURLs>(urls.back()).push_back(url);
            } else {
              urls.push_back(TabGroupURLs{url});
            }
            current_group_id = *group_id;
          } else {
            urls.push_back(url);
            current_group_id = std::nullopt;
          }
        }
        return urls;
      },
      model);
}

base::RepeatingCallback<PinnedURLs()> GetPinnedTabOrder(TabStripModel* model) {
  return base::BindRepeating(
      [](TabStripModel* model) {
        PinnedURLs urls;
        for (auto i = 0; i < model->count(); ++i) {
          tabs::TabInterface* tab = model->GetTabAtIndex(i);
          if (!tab->IsPinned()) {
            break;
          }
          urls.push_back(tab->GetContents()->GetURL().spec());
        }
        return urls;
      },
      model);
}

base::RepeatingCallback<size_t()> GetBrowserCount() {
  return base::BindRepeating(
      []() { return GlobalBrowserCollection::GetInstance()->GetSize(); });
}

base::RepeatingCallback<bool()> GetDragActive() {
  return base::BindRepeating([]() { return TabDragController::IsActive(); });
}

BrowserWindowInterface& GetLatestBrowser() {
  CHECK(!GlobalBrowserCollection::GetInstance()->IsEmpty());
  BrowserWindowInterface* latest_browser = nullptr;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&latest_browser](BrowserWindowInterface* browser) {
        latest_browser = browser;
        return true;
      });
  CHECK(latest_browser);
  return *latest_browser;
}

}  // namespace

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSecondTab);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kThirdTab);
DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<size_t>,
                                    kBrowserCountPoller);
DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                    kDragStatePoller);
DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                    kDetachedWindowVisiblePoller);
DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<URLs>,
                                    kTabOrderPoller);
DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<PinnedURLs>,
                                    kPinnedTabOrderPoller);
DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<int>,
                                    kScrollOffsetPoller);

class TabDragTestBase
    : public TabStripBrowserTestMixin<InteractiveBrowserTest> {
 public:
  TabDragTestBase() = default;
  ~TabDragTestBase() override = default;

  TabStripOrientation GetInitialOrientation() const override {
    return orientation();
  }
  virtual TabStripOrientation orientation() const = 0;
  virtual bool is_rtl() const = 0;
  bool is_horizontal() const {
    return orientation() == TabStripOrientation::kHorizontal;
  }
  int LeadingStep() const { return (is_horizontal() && is_rtl()) ? 1 : -1; }
  int TrailingStep() const { return -LeadingStep(); }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    TabStripBrowserTestMixin<InteractiveBrowserTest>::SetUpCommandLine(
        command_line);
    if (is_rtl()) {
      command_line->AppendSwitchASCII(::switches::kForceUIDirection,
                                      ::switches::kForceDirectionRTL);
      command_line->AppendSwitchASCII(::switches::kForceTextDirection,
                                      ::switches::kForceDirectionRTL);
    }
  }

  void SetUp() override {
#if defined(USE_AURA)
    // This needs to be disabled as it can interfere with when events are
    // processed. In particular if input throttling is turned on, then when an
    // event ack runs the event may not have been processed.
    aura::Env::set_initial_throttle_input_on_resize_for_testing(false);
#endif
    TabStripBrowserTestMixin<InteractiveBrowserTest>::SetUp();
  }

 protected:

  BrowserView& GetBrowserView() {
    BrowserView* browser_view =
        BrowserView::GetBrowserViewForBrowser(browser());
    EXPECT_TRUE(browser_view != nullptr);
    return *browser_view;
  }

  auto RunScheduledLayout() {
    return Do([&]() { views::test::RunScheduledLayout(&GetBrowserView()); });
  }

  BaseTabStripRegionView* GetTabStripRegionView() {
    return static_cast<BaseTabStripRegionView*>(
        GetBrowserView().tab_strip_view());
  }

  TabStripView* GetTabStripView() {
    auto* region_view = GetTabStripRegionView();
    return region_view
               ? static_cast<TabStripView*>(region_view->GetTabStripView())
               : nullptr;
  }

  UnpinnedTabContainerView* GetUnpinnedContainer() {
    auto* region_view = GetTabStripRegionView();
    return region_view ? region_view->GetUnpinnedTabsContainer() : nullptr;
  }

  TabGroupView* GetTabGroupViewAt(int group_index) {
    TabStripModel* model = browser()->GetTabStripModel();
    std::vector<tab_groups::TabGroupId> groups;
    for (int i = 0; i < model->count(); ++i) {
      std::optional<tab_groups::TabGroupId> group = model->GetTabGroupForTab(i);
      if (group.has_value() && (groups.empty() || groups.back() != *group)) {
        groups.push_back(*group);
      }
    }
    if (static_cast<size_t>(group_index) >= groups.size()) {
      return nullptr;
    }
    RootTabCollectionNode* root_node =
        GetTabStripRegionView()->root_node_for_testing();
    const TabGroup* tab_group =
        model->group_model()->GetTabGroup(groups[group_index]);
    return root_node && tab_group
               ? views::AsViewClass<TabGroupView>(
                     root_node
                         ->GetNodeForHandle(tab_group->GetCollectionHandle())
                         ->view())
               : nullptr;
  }

  views::View* GetTabViewAt(int tab_index) {
    TabStripModel* tab_strip_model = browser()->GetTabStripModel();
    tabs::TabInterface* tab = tab_strip_model->GetTabAtIndex(tab_index);
    RootTabCollectionNode* root_node =
        GetTabStripRegionView()->root_node_for_testing();
    return root_node ? root_node->GetNodeForHandle(tab->GetHandle())->view()
                     : nullptr;
  }

  auto NameTabViewAt(std::string_view tab_name, int tab_index) {
    return NameView(tab_name, base::BindLambdaForTesting([&, tab_index]() {
                      return GetTabViewAt(tab_index);
                    }));
  }

  auto StartDragBetweenTabs(int from_tab_index, int to_tab_index) {
    const char kTabToDragFrom[] = "Tab to drag";
    const char kTabToDragTo[] = "Tab to drag to";
    return Steps(
        Log("Start drag from " + base::NumberToString(from_tab_index) + " to " +
            base::NumberToString(to_tab_index)),
        NameTabViewAt(kTabToDragFrom, from_tab_index),
        NameTabViewAt(kTabToDragTo, to_tab_index), MoveMouseTo(kTabToDragFrom),
        ClickMouse(ui_controls::LEFT, /*release=*/false),
        // Poll state before moving mouse in touch mode to do a long press.
        If([this]() { return mouse_util().GetTouchMode(); },
           Then(Steps(PollState(kDragStatePoller, GetDragActive()),
                      WaitForState(kDragStatePoller, true)))),
        MoveMouseTo(kTabToDragTo), RunScheduledLayout());
  }

  auto StartDragFromGroupToTab(int from_group_index, int to_tab_index) {
    const char kGroupToDragFrom[] = "Group to drag";
    const char kTabToDragTo[] = "Tab to drag to";
    return Steps(
        Log("Start drag from group" + base::NumberToString(from_group_index) +
            " to " + base::NumberToString(to_tab_index)),
        NameDescendantViewByType<TabGroupHeaderView>(
            kBrowserViewElementId, kGroupToDragFrom, from_group_index),
        NameTabViewAt(kTabToDragTo, to_tab_index),
        MoveMouseTo(kGroupToDragFrom),
        DragMouseTo(kTabToDragTo, CenterPoint(), /*release=*/false),
        RunScheduledLayout());
  }

  auto ContinueDragToTab(int to_tab_index) {
    const char kTabToDragTo[] = "Tab to drag to";
    return Steps(
        Log("Continue drag to tab at " + base::NumberToString(to_tab_index)),
        NameTabViewAt(kTabToDragTo, to_tab_index), MoveMouseTo(kTabToDragTo),
        RunScheduledLayout());
  }

  auto StartDragTabByOffset(int from_tab_index, const gfx::Vector2d& offset) {
    const char kTabToDragFrom[] = "Tab to drag";
    return Steps(
        Log("Start drag tab " + base::NumberToString(from_tab_index)),
        NameTabViewAt(kTabToDragFrom, from_tab_index),
        MoveMouseTo(kTabToDragFrom),
        ClickMouse(ui_controls::LEFT, /*release=*/false),
        MoveMouseTo(
            kTabToDragFrom,
            base::BindOnce(
                [](gfx::Vector2d drag_offset, ui::TrackedElement* element) {
                  return element->GetScreenBounds().CenterPoint() + drag_offset;
                },
                offset))
            .SetMustRemainVisible(false),
        RunScheduledLayout());
  }

  auto PressEscAsync() {
    return Do([&]() {
      ASSERT_TRUE(ui_controls::SendKeyPress(
          GetLatestBrowser().GetWindow()->GetNativeWindow(), ui::VKEY_ESCAPE,
          false, false, false, false));
    });
  }

  // TODO(crbug.com/582409410): Remove this once the remaining Windows nested
  // run loop timer leak on mouse release is fixed (see crrev.com/c/7915696),
  // and use ReleaseMouse() instead.
  auto ReleaseMouseAsync() {
    return Do([&]() {
      ASSERT_TRUE(ui_controls::SendMouseEvents(
          ui_controls::MouseButton::LEFT, ui_controls::MouseButtonState::UP));
    });
  }

  auto AddTabsToNewGroup(const std::vector<int>& indices) {
    return Do([&]() {
      browser()->GetTabStripModel()->AddToNewGroup(indices);
      views::test::RunScheduledLayout(&GetBrowserView());
    });
  }

  auto AddTabsToNewSplit(int index1, int index2) {
    return Do([&, index1, index2] {
      auto* tab_strip_model = browser()->GetTabStripModel();
      tab_strip_model->ActivateTabAt(
          index1, TabStripUserGestureDetails(
                      TabStripUserGestureDetails::GestureType::kOther));
      tab_strip_model->AddToNewSplit(
          {index2}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);
      views::test::RunScheduledLayout(&GetBrowserView());
    });
  }

  auto SelectTabAt(int tab_index) {
    const char kTabToSelect[] = "Tab to select";
    return Steps(NameTabViewAt(kTabToSelect, tab_index),
                 MoveMouseTo(kTabToSelect),
                 ClickMouse(ui_controls::MouseButton::LEFT, /*release=*/true,
                            TabSelectModifier()));
  }

  auto PinTabAt(int tab_index) {
    return Do([&, tab_index]() {
      browser()->GetTabStripModel()->SetTabPinned(tab_index, true);
      views::test::RunScheduledLayout(&GetBrowserView());
    });
  }

  auto GetScrollOffset() {
    return base::BindRepeating(
        [](TabDragTestBase* test) {
          auto* scroll_view =
              test->GetTabStripView()->unpinned_tabs_scroll_view();
          const gfx::PointF offset = scroll_view->CurrentOffset();
          return static_cast<int>(test->is_horizontal() ? offset.x()
                                                        : offset.y());
        },
        base::Unretained(this));
  }

  auto NameScrollView(const char* name) {
    return NameView(name, base::BindLambdaForTesting([this]() {
                      return static_cast<views::View*>(
                          GetTabStripView()->unpinned_tabs_scroll_view());
                    }));
  }

  views::View* GetDetachedTabView() {
    BrowserWindowInterface& detached_browser = GetLatestBrowser();
    auto* detached_browser_view =
        BrowserView::GetBrowserViewForBrowser(&detached_browser);
    views::test::RunScheduledLayout(detached_browser_view);
    auto* region = views::AsViewClass<BaseTabStripRegionView>(
        detached_browser_view->tab_strip_view());
    return region->root_node_for_testing()
        ->GetNodeForHandle(
            detached_browser.GetTabStripModel()->GetTabAtIndex(0)->GetHandle())
        ->view();
  }

  auto WaitForDetachedWindowVisible() {
    return Steps(PollState(kDetachedWindowVisiblePoller,
                           []() {
                             BrowserWindowInterface& latest =
                                 GetLatestBrowser();
                             BrowserView* browser_view =
                                 BrowserView::GetBrowserViewForBrowser(&latest);
                             views::Widget* widget = browser_view->GetWidget();
                             return widget->IsVisible() ||
                                    !widget->IsMoveLoopSupported();
                           }),
                 WaitForState(kDetachedWindowVisiblePoller, true),
                 StopObservingState(kDetachedWindowVisiblePoller),
                 // Move the mouse slightly so the move loop positions the
                 // detached window on X11.
                 MoveMouseTo(base::BindLambdaForTesting([]() {
                   return display::Screen::Get()->GetCursorScreenPoint() +
                          gfx::Vector2d(0, 10);
                 })));
  }

  auto MoveMouseOutOfTabstrip() {
    return MoveMouseTo(base::BindLambdaForTesting([this]() {
      return GetBrowserView().GetBoundsInScreen().CenterPoint();
    }));
  }

  auto CollapseGroup(int group_index) {
    return Do([&, group_index]() {
      TabStripModel* model = browser()->GetTabStripModel();
      std::vector<tab_groups::TabGroupId> groups =
          model->group_model()->ListTabGroups();
      ASSERT_LT(static_cast<size_t>(group_index), groups.size());
      TabGroup* group = model->group_model()->GetTabGroup(groups[group_index]);
      GetTabStripRegionView()
          ->root_node_for_testing()
          ->GetController()
          ->ToggleTabGroupCollapsedState(
              group, ToggleTabGroupCollapsedStateOrigin::kMenuAction);
      views::test::RunScheduledLayout(&GetBrowserView());
    });
  }

  DraggedTabsContainer* GetHandlingDragContainer() {
    DraggedTabsContainer* handling = nullptr;
    if (GetUnpinnedContainer()->IsHandlingDrag()) {
      handling = GetUnpinnedContainer();
    }
    TabStripModel* model = browser()->GetTabStripModel();
    RootTabCollectionNode* root_node =
        GetTabStripRegionView()->root_node_for_testing();
    for (const tab_groups::TabGroupId& group_id :
         model->group_model()->ListTabGroups()) {
      const TabGroup* tab_group = model->group_model()->GetTabGroup(group_id);
      auto* group_view =
          root_node && tab_group
              ? views::AsViewClass<TabGroupView>(
                    root_node
                        ->GetNodeForHandle(tab_group->GetCollectionHandle())
                        ->view())
              : nullptr;
      if (group_view && group_view->IsHandlingDrag()) {
        EXPECT_EQ(nullptr, handling);
        handling = group_view;
      }
    }
    return handling;
  }

  auto StartDragAtTab(int tab_index) {
    return Do([this, tab_index]() {
      views::View* tab_view = GetTabViewAt(tab_index);
      ASSERT_NE(nullptr, tab_view);
      current_mouse_pos_ = tab_view->GetBoundsInScreen().CenterPoint();
      ASSERT_TRUE(mouse_util().PerformGestures(
          views::test::InteractionTestUtilMouse::GestureParams(
              GetBrowserView().GetNativeWindow()),
          views::test::InteractionTestUtilMouse::MoveTo(current_mouse_pos_),
          views::test::InteractionTestUtilMouse::MouseDown(ui_controls::LEFT)));
      views::test::RunScheduledLayout(&GetBrowserView());
    });
  }

  void StepDrag(int step) {
    if (is_horizontal()) {
      current_mouse_pos_.Offset(step, 0);
    } else {
      current_mouse_pos_.Offset(0, step);
    }

    ASSERT_TRUE(mouse_util().PerformGestures(
        views::test::InteractionTestUtilMouse::GestureParams(
            GetBrowserView().GetNativeWindow()),
        views::test::InteractionTestUtilMouse::MoveTo(current_mouse_pos_)));
    views::test::RunScheduledLayout(&GetBrowserView());
  }

  auto DragToContainerIncrementally(
      base::RepeatingCallback<DraggedTabsContainer*()> get_target_container,
      int step) {
    return Do([this, get_target_container, step]() {
      const gfx::Rect draggable_bounds =
          GetTabStripRegionView()->GetTabStripDraggableBounds();
      while (GetHandlingDragContainer() != get_target_container.Run()) {
        StepDrag(step);
        if (HasFatalFailure()) {
          return;
        }
        ASSERT_TRUE(draggable_bounds.Contains(current_mouse_pos_))
            << "Reached edge of draggable bounds without entering target "
               "container";
      }
      // Keep dragging in order to verify that we don't immediately transition
      // back to the initial container on the next drag update. This also
      // verifies that there is more than just 1dp of space between two tab
      // groups where dragged tabs are placed in the unpinned container.
      for (int extra_steps = 0; extra_steps < 3; ++extra_steps) {
        StepDrag(step);
        if (HasFatalFailure()) {
          return;
        }
        EXPECT_EQ(get_target_container.Run(), GetHandlingDragContainer());
      }
    });
  }

  void AddTabsUntilScrolling() {
    auto* scroll_view = GetTabStripView()->unpinned_tabs_scroll_view();
    while (!scroll_view->IsHorizontalContentOverflowing()) {
      chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                       /*foreground=*/false);
      views::test::RunScheduledLayout(&GetBrowserView());
    }
  }

  void AddHiddenTabsUntilScrolling(int extra_tabs = 0) {
    constexpr int kMaxTabs = 100;
    views::ScrollView* scroll_view =
        GetTabStripView()->unpinned_tabs_scroll_view();
    TabStripModel* model = browser()->GetTabStripModel();
    auto is_overflowing = [&]() {
      return is_horizontal() ? scroll_view->IsHorizontalContentOverflowing()
                             : scroll_view->IsVerticalContentOverflowing();
    };
    auto append_hidden_tab = [&]() {
      content::WebContents::CreateParams params(
          browser()->GetProfile(),
          model->GetWebContentsAt(0)->GetSiteInstance());
      params.initially_hidden = true;
      model->InsertWebContentsAt(model->count(),
                                 content::WebContents::Create(params),
                                 ADD_INHERIT_OPENER);
    };
    views::test::RunScheduledLayout(&GetBrowserView());
    while (!is_overflowing() && model->count() < kMaxTabs) {
      append_hidden_tab();
      views::test::RunScheduledLayout(&GetBrowserView());
    }
    for (int i = 0; i < extra_tabs && model->count() < kMaxTabs; ++i) {
      append_hidden_tab();
    }
  }

  void RemoveTabsUntilNotScrolling() {
    auto* scroll_view = GetTabStripView()->unpinned_tabs_scroll_view();
    TabStripModel* model = browser()->GetTabStripModel();
    while (scroll_view->IsHorizontalContentOverflowing()) {
      model->CloseWebContentsAt(model->count() - 1, TabCloseTypes::CLOSE_NONE);
      views::test::RunScheduledLayout(&GetBrowserView());
    }
  }

  auto SelectTabsInRange(int first_index, int last_index) {
    return Do([this, first_index, last_index]() {
      ui::ListSelectionModel selection;
      // Keep `first_index` active so the middle tab in the range is selected
      // but inactive (avoiding the centered close button on compressed active
      // tabs when starting a drag from the middle tab's center).
      selection.SetSelectedIndex(first_index);
      for (int i = first_index; i <= last_index; ++i) {
        selection.AddIndexToSelection(i);
      }
      browser()->GetTabStripModel()->SetSelectionFromModel(selection);
      views::test::RunScheduledLayout(&GetBrowserView());
    });
  }

  void TestDragOutOfAndIntoGroup() {
#if BUILDFLAG(IS_OZONE)
    if (ui::OzonePlatform::RunningOnWaylandForTest()) {
      GTEST_SKIP() << "Incremental dragging times out on Wayland Mutter";
    }
#endif

    TabStripModel* tab_strip_model = browser()->GetTabStripModel();
    ASSERT_NE(nullptr, tab_strip_model);
    const int leading_step = LeadingStep();
    const int trailing_step = TrailingStep();

    RunTestSequence(
        AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
        AddTabsToNewGroup({0, 1}),
        CheckResult([&]() { return GetTabOrder(tab_strip_model).Run(); },
                    URLs({
                        TabGroupURLs({
                            url::kAboutBlankURL,
                            chrome::kChromeUIBookmarksURL,
                        }),
                    })),
        // Drag the first tab out of the leading edge of the group, then back
        // in.
        StartDragAtTab(0),
        DragToContainerIncrementally(
            base::BindLambdaForTesting([this]() -> DraggedTabsContainer* {
              return GetUnpinnedContainer();
            }),
            leading_step),
        CheckResult([&]() { return GetTabOrder(tab_strip_model).Run(); },
                    URLs({
                        url::kAboutBlankURL,
                        TabGroupURLs({
                            chrome::kChromeUIBookmarksURL,
                        }),
                    })),
        DragToContainerIncrementally(
            base::BindLambdaForTesting([this]() -> DraggedTabsContainer* {
              return GetTabGroupViewAt(0);
            }),
            trailing_step),
        CheckResult([&]() { return GetTabOrder(tab_strip_model).Run(); },
                    URLs({
                        TabGroupURLs({
                            url::kAboutBlankURL,
                            chrome::kChromeUIBookmarksURL,
                        }),
                    })),
        ReleaseMouse(), PollState(kDragStatePoller, GetDragActive()),
        WaitForState(kDragStatePoller, false),
        StopObservingState(kDragStatePoller),

        // Drag the second tab out of the trailing edge of the group, then back
        // in.
        StartDragAtTab(1),
        DragToContainerIncrementally(
            base::BindLambdaForTesting([this]() -> DraggedTabsContainer* {
              return GetUnpinnedContainer();
            }),
            trailing_step),
        CheckResult([&]() { return GetTabOrder(tab_strip_model).Run(); },
                    URLs({
                        TabGroupURLs({
                            url::kAboutBlankURL,
                        }),
                        chrome::kChromeUIBookmarksURL,
                    })),
        DragToContainerIncrementally(
            base::BindLambdaForTesting([this]() -> DraggedTabsContainer* {
              return GetTabGroupViewAt(0);
            }),
            leading_step),
        CheckResult([&]() { return GetTabOrder(tab_strip_model).Run(); },
                    URLs({
                        TabGroupURLs({
                            url::kAboutBlankURL,
                            chrome::kChromeUIBookmarksURL,
                        }),
                    })),
        ReleaseMouse(), PollState(kDragStatePoller, GetDragActive()),
        WaitForState(kDragStatePoller, false));
  }

  gfx::Point current_mouse_pos_;

  gfx::AnimationTestApi::RenderModeResetter disable_animation_ =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
};

class TabDragTest : public TabDragTestBase,
                    public testing::WithParamInterface<
                        std::tuple<TabStripOrientation, bool>> {
 public:
  TabStripOrientation orientation() const override {
    return std::get<0>(GetParam());
  }
  bool is_rtl() const override { return std::get<1>(GetParam()); }
};

IN_PROC_BROWSER_TEST_P(TabDragTest, DragWithinUnpinnedContainer) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),

      StartDragBetweenTabs(2, 1), PollState(kDragStatePoller, GetDragActive()),
      WaitForState(kDragStatePoller, true),
      PollState(kTabOrderPoller, GetTabOrder(tab_strip_model)),
      WaitForState(kTabOrderPoller,
                   URLs({url::kAboutBlankURL, chrome::kChromeUISettingsURL,
                         chrome::kChromeUIBookmarksURL})),

      ContinueDragToTab(2),
      WaitForState(kTabOrderPoller,
                   URLs({url::kAboutBlankURL, chrome::kChromeUIBookmarksURL,
                         chrome::kChromeUISettingsURL})),

      ContinueDragToTab(0),
      WaitForState(kTabOrderPoller,
                   URLs({chrome::kChromeUISettingsURL, url::kAboutBlankURL,
                         chrome::kChromeUIBookmarksURL})),

      // Release the drag and ensure tab ordering remains.
      ReleaseMouse(), WaitForState(kDragStatePoller, false), Do([&]() {
        ASSERT_EQ(3, tab_strip_model->count());
        EXPECT_EQ(GURL(chrome::kChromeUISettingsURL),
                  tab_strip_model->GetWebContentsAt(0)->GetURL());
        EXPECT_EQ(GURL(url::kAboutBlankURL),
                  tab_strip_model->GetWebContentsAt(1)->GetURL());
        EXPECT_EQ(GURL(chrome::kChromeUIBookmarksURL),
                  tab_strip_model->GetWebContentsAt(2)->GetURL());
      }));
}

// This test uses an experimental API to replace mouse events with touch events.
// It is currently only supported on Ash Chrome.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_DragWithinUnpinnedContainerTouch DragWithinUnpinnedContainerTouch
#else
#define MAYBE_DragWithinUnpinnedContainerTouch \
  DISABLED_DragWithinUnpinnedContainerTouch
#endif
IN_PROC_BROWSER_TEST_P(TabDragTest, MAYBE_DragWithinUnpinnedContainerTouch) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      Check([this]() { return mouse_util().SetTouchMode(true); }),
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),

      StartDragBetweenTabs(2, 1),
      PollState(kTabOrderPoller, GetTabOrder(tab_strip_model)),
      WaitForState(kTabOrderPoller,
                   URLs({url::kAboutBlankURL, chrome::kChromeUISettingsURL,
                         chrome::kChromeUIBookmarksURL})),

      ContinueDragToTab(2),
      WaitForState(kTabOrderPoller,
                   URLs({url::kAboutBlankURL, chrome::kChromeUIBookmarksURL,
                         chrome::kChromeUISettingsURL})),

      ContinueDragToTab(0),
      WaitForState(kTabOrderPoller,
                   URLs({chrome::kChromeUISettingsURL, url::kAboutBlankURL,
                         chrome::kChromeUIBookmarksURL})),

      // Release the drag and ensure tab ordering remains.
      ReleaseMouse(), WaitForState(kDragStatePoller, false), Do([&]() {
        ASSERT_EQ(3, tab_strip_model->count());
        EXPECT_EQ(GURL(chrome::kChromeUISettingsURL),
                  tab_strip_model->GetWebContentsAt(0)->GetURL());
        EXPECT_EQ(GURL(url::kAboutBlankURL),
                  tab_strip_model->GetWebContentsAt(1)->GetURL());
        EXPECT_EQ(GURL(chrome::kChromeUIBookmarksURL),
                  tab_strip_model->GetWebContentsAt(2)->GetURL());
      }));
}

#if BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_P(TabDragTest, TouchTapSelectsTab) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      Do([&]() {
        tab_strip_model->ActivateTabAt(0);
        views::test::RunScheduledLayout(&GetBrowserView());
      }),
      CheckResult([&]() { return tab_strip_model->active_index(); }, 0),
      Do([&]() {
        views::View* tab1_view = GetTabViewAt(1);
        ASSERT_NE(nullptr, tab1_view);
        gfx::Point tap_point = tab1_view->GetBoundsInScreen().CenterPoint();

        // Simulate realistic finger touch with radius and slight movement
        // exceeding ChromeOS 6px touch slop.
        ui::test::EventGenerator generator(
            views::GetRootWindow(GetBrowserView().GetWidget()),
            GetBrowserView().GetNativeWindow());
        generator.SetTouchRadius(15, 15);
        generator.PressTouch(tap_point);
        generator.MoveTouchBy(10, 0);
        generator.ReleaseTouch();
      }),
      CheckResult([&]() { return tab_strip_model->active_index(); }, 1),
      Do([&]() {
        views::View* tab0_view = GetTabViewAt(0);
        ASSERT_NE(nullptr, tab0_view);
        gfx::Point tap_point = tab0_view->GetBoundsInScreen().CenterPoint();

        // Simulate stylus/pen tap with slight movement exceeding touch slop.
        ui::test::EventGenerator generator(
            views::GetRootWindow(GetBrowserView().GetWidget()),
            GetBrowserView().GetNativeWindow());
        generator.SetTouchPointerType(ui::EventPointerType::kPen);
        generator.PressTouch(tap_point);
        generator.MoveTouchBy(8, 0);
        generator.ReleaseTouch();
      }),
      CheckResult([&]() { return tab_strip_model->active_index(); }, 0));
}
#endif

IN_PROC_BROWSER_TEST_P(TabDragTest, CancelDragWithinUnpinnedContainer) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),

      StartDragBetweenTabs(2, 1), PollState(kDragStatePoller, GetDragActive()),
      WaitForState(kDragStatePoller, true),
      PollState(kTabOrderPoller, GetTabOrder(tab_strip_model)),
      WaitForState(kTabOrderPoller,
                   URLs({url::kAboutBlankURL, chrome::kChromeUISettingsURL,
                         chrome::kChromeUIBookmarksURL})),

      PressEscAsync(), WaitForState(kDragStatePoller, false), Do([&]() {
        ASSERT_EQ(3, tab_strip_model->count());
        EXPECT_EQ(GURL(url::kAboutBlankURL),
                  tab_strip_model->GetWebContentsAt(0)->GetURL());
        EXPECT_EQ(GURL(chrome::kChromeUIBookmarksURL),
                  tab_strip_model->GetWebContentsAt(1)->GetURL());
        EXPECT_EQ(GURL(chrome::kChromeUISettingsURL),
                  tab_strip_model->GetWebContentsAt(2)->GetURL());
      }));
}

IN_PROC_BROWSER_TEST_P(TabDragTest,
                       CancelDragFromUnselectedTabInScrollableTabStrip) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  tabs::TabInterface* original_tab_0 = nullptr;
  tabs::TabInterface* original_tab_1 = nullptr;
  tabs::TabInterface* original_tab_2 = nullptr;

  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      Do([&]() {
        AddHiddenTabsUntilScrolling();
        tab_strip_model->ActivateTabAt(
            0, TabStripUserGestureDetails(
                   TabStripUserGestureDetails::GestureType::kOther));
        original_tab_0 = tab_strip_model->GetTabAtIndex(0);
        original_tab_1 = tab_strip_model->GetTabAtIndex(1);
        original_tab_2 = tab_strip_model->GetTabAtIndex(2);
      }),
      RunScheduledLayout(), PollState(kScrollOffsetPoller, GetScrollOffset()),
      WaitForState(kScrollOffsetPoller, 0), Do([&]() {
        auto* scroll_view = GetTabStripView()->unpinned_tabs_scroll_view();
        ASSERT_TRUE(is_horizontal()
                        ? scroll_view->IsHorizontalContentOverflowing()
                        : scroll_view->IsVerticalContentOverflowing());
        ASSERT_EQ(0, tab_strip_model->active_index());
        ASSERT_TRUE(tab_strip_model->IsTabSelected(0));
        ASSERT_FALSE(tab_strip_model->IsTabSelected(1));
      }),

      // Start dragging unselected tab 1 to index 2 while tab 0 was active.
      StartDragBetweenTabs(1, 2), PollState(kDragStatePoller, GetDragActive()),
      WaitForState(kDragStatePoller, true),
      CheckResult(
          [&]() { return tab_strip_model->GetIndexOfTab(original_tab_1); }, 2),

      // Cancel the drag with ESC. The dragged tab should revert to index 1 and
      // the originally active tab (tab 0) should remain at index 0 and active.
      PressEscAsync(), WaitForState(kDragStatePoller, false), Do([&]() {
        EXPECT_EQ(0, tab_strip_model->active_index());
        EXPECT_TRUE(tab_strip_model->IsTabSelected(0));
        EXPECT_FALSE(tab_strip_model->IsTabSelected(1));
        EXPECT_EQ(0, tab_strip_model->GetIndexOfTab(original_tab_0));
        EXPECT_EQ(1, tab_strip_model->GetIndexOfTab(original_tab_1));
        EXPECT_EQ(2, tab_strip_model->GetIndexOfTab(original_tab_2));
      }));
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragSplitTabs) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFourthTab);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      AddInstrumentedTab(kFourthTab, GURL(chrome::kChromeUIVersionURL), 3),
      AddTabsToNewSplit(2, 3),
      PollState(kTabOrderPoller, GetTabOrder(tab_strip_model)),
      WaitForState(kTabOrderPoller, URLs({
                                        url::kAboutBlankURL,
                                        chrome::kChromeUIBookmarksURL,
                                        chrome::kChromeUISettingsURL,
                                        chrome::kChromeUIVersionURL,
                                    })),
      StartDragBetweenTabs(2, 0), PollState(kDragStatePoller, GetDragActive()),
      WaitForState(kDragStatePoller, true),
      WaitForState(kTabOrderPoller, URLs({
                                        chrome::kChromeUISettingsURL,
                                        chrome::kChromeUIVersionURL,
                                        url::kAboutBlankURL,
                                        chrome::kChromeUIBookmarksURL,
                                    })),
      ContinueDragToTab(2),
      WaitForState(kTabOrderPoller, URLs({
                                        url::kAboutBlankURL,
                                        chrome::kChromeUISettingsURL,
                                        chrome::kChromeUIVersionURL,
                                        chrome::kChromeUIBookmarksURL,
                                    })),
      ReleaseMouse());
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragOverSplit) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFourthTab);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      AddInstrumentedTab(kFourthTab, GURL(chrome::kChromeUIVersionURL), 3),
      AddTabsToNewSplit(2, 3),
      PollState(kTabOrderPoller, GetTabOrder(tab_strip_model)),
      WaitForState(kTabOrderPoller, URLs({
                                        url::kAboutBlankURL,
                                        chrome::kChromeUIBookmarksURL,
                                        chrome::kChromeUISettingsURL,
                                        chrome::kChromeUIVersionURL,
                                    })),
      StartDragBetweenTabs(1, 0), PollState(kDragStatePoller, GetDragActive()),
      WaitForState(kDragStatePoller, true),
      WaitForState(kTabOrderPoller, URLs({
                                        chrome::kChromeUIBookmarksURL,
                                        url::kAboutBlankURL,
                                        chrome::kChromeUISettingsURL,
                                        chrome::kChromeUIVersionURL,
                                    })),
      // Dragging from index 0 to index 2 (split) should put the dragged tab to
      // index 3.
      ContinueDragToTab(2),
      WaitForState(kTabOrderPoller, URLs({
                                        url::kAboutBlankURL,
                                        chrome::kChromeUISettingsURL,
                                        chrome::kChromeUIVersionURL,
                                        chrome::kChromeUIBookmarksURL,
                                    })),
      ReleaseMouse());
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragOverSplitInGroup) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFourthTab);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      AddInstrumentedTab(kFourthTab, GURL(chrome::kChromeUIVersionURL), 3),
      AddTabsToNewGroup({0, 1, 2, 3}), AddTabsToNewSplit(2, 3),
      PollState(kTabOrderPoller, GetTabOrder(tab_strip_model)),
      WaitForState(kTabOrderPoller, URLs({
                                        TabGroupURLs({
                                            url::kAboutBlankURL,
                                            chrome::kChromeUIBookmarksURL,
                                            chrome::kChromeUISettingsURL,
                                            chrome::kChromeUIVersionURL,
                                        }),
                                    })),
      StartDragBetweenTabs(1, 0), PollState(kDragStatePoller, GetDragActive()),
      WaitForState(kDragStatePoller, true), ContinueDragToTab(2),
      WaitForState(kTabOrderPoller, URLs({
                                        TabGroupURLs({
                                            url::kAboutBlankURL,
                                            chrome::kChromeUISettingsURL,
                                            chrome::kChromeUIVersionURL,
                                            chrome::kChromeUIBookmarksURL,
                                        }),
                                    })),
      // Dragging from index 3 to index 2 (split) should put the dragged tab to
      // index 1.
      ContinueDragToTab(2),
      WaitForState(kTabOrderPoller, URLs({
                                        TabGroupURLs({
                                            url::kAboutBlankURL,
                                            chrome::kChromeUIBookmarksURL,
                                            chrome::kChromeUISettingsURL,
                                            chrome::kChromeUIVersionURL,
                                        }),
                                    })),
      ReleaseMouse());
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragMultipleTabs) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      SelectTabAt(1),
      CheckResult(
          [this]() { return browser()->GetTabStripModel()->IsTabSelected(1); },
          true),
      CheckResult(
          [this]() { return browser()->GetTabStripModel()->IsTabSelected(2); },
          true),
      StartDragBetweenTabs(2, 0),
      PollState(kTabOrderPoller, GetTabOrder(tab_strip_model)),
      WaitForState(kTabOrderPoller, URLs({
                                        chrome::kChromeUIBookmarksURL,
                                        chrome::kChromeUISettingsURL,
                                        url::kAboutBlankURL,
                                    })),
      ReleaseMouse());
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragMultipleTabsInGroup) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFourthTab);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddTabsToNewGroup({0, 1}),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      AddInstrumentedTab(kFourthTab, GURL(chrome::kChromeUIVersionURL), 3),
      PollState(kTabOrderPoller, GetTabOrder(tab_strip_model)),
      WaitForState(kTabOrderPoller, URLs({
                                        TabGroupURLs({
                                            url::kAboutBlankURL,
                                            chrome::kChromeUIBookmarksURL,
                                        }),
                                        chrome::kChromeUISettingsURL,
                                        chrome::kChromeUIVersionURL,
                                    })),
      SelectTabAt(2),
      CheckResult(
          [this]() { return browser()->GetTabStripModel()->IsTabSelected(3); },
          true),
      CheckResult(
          [this]() { return browser()->GetTabStripModel()->IsTabSelected(2); },
          true),
      StartDragBetweenTabs(2, 1),
      WaitForState(kTabOrderPoller, URLs({
                                        TabGroupURLs({
                                            url::kAboutBlankURL,
                                            chrome::kChromeUISettingsURL,
                                            chrome::kChromeUIVersionURL,
                                            chrome::kChromeUIBookmarksURL,
                                        }),
                                    })),
      ContinueDragToTab(0),
      WaitForState(kTabOrderPoller, URLs({
                                        TabGroupURLs({
                                            chrome::kChromeUISettingsURL,
                                            chrome::kChromeUIVersionURL,
                                            url::kAboutBlankURL,
                                            chrome::kChromeUIBookmarksURL,
                                        }),
                                    })),
      ReleaseMouse());
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragWithinGroup) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      AddTabsToNewGroup({0, 1, 2}),
      PollState(kTabOrderPoller, GetTabOrder(tab_strip_model)),
      WaitForState(kTabOrderPoller, URLs({
                                        TabGroupURLs({
                                            url::kAboutBlankURL,
                                            chrome::kChromeUIBookmarksURL,
                                            chrome::kChromeUISettingsURL,
                                        }),
                                    })),
      StartDragBetweenTabs(2, 1),
      WaitForState(kTabOrderPoller, URLs({TabGroupURLs({
                                        url::kAboutBlankURL,
                                        chrome::kChromeUISettingsURL,
                                        chrome::kChromeUIBookmarksURL,
                                    })})),
      ContinueDragToTab(0),
      WaitForState(kTabOrderPoller, URLs({TabGroupURLs({
                                        chrome::kChromeUISettingsURL,
                                        url::kAboutBlankURL,
                                        chrome::kChromeUIBookmarksURL,
                                    })})),
      ContinueDragToTab(2),
      WaitForState(kTabOrderPoller, URLs({TabGroupURLs({
                                        url::kAboutBlankURL,
                                        chrome::kChromeUIBookmarksURL,
                                        chrome::kChromeUISettingsURL,
                                    })})),
      ReleaseMouse(), Do([&]() {
        ASSERT_EQ(3, tab_strip_model->count());
        EXPECT_EQ(GURL(url::kAboutBlankURL),
                  tab_strip_model->GetWebContentsAt(0)->GetURL());
        EXPECT_EQ(GURL(chrome::kChromeUIBookmarksURL),
                  tab_strip_model->GetWebContentsAt(1)->GetURL());
        EXPECT_EQ(GURL(chrome::kChromeUISettingsURL),
                  tab_strip_model->GetWebContentsAt(2)->GetURL());
      }));
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragOutOfGroup) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddTabsToNewGroup({0, 1}),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      PollState(kTabOrderPoller, GetTabOrder(tab_strip_model)),
      WaitForState(kTabOrderPoller, URLs({
                                        TabGroupURLs({
                                            url::kAboutBlankURL,
                                            chrome::kChromeUIBookmarksURL,
                                        }),
                                        chrome::kChromeUISettingsURL,
                                    })),
      StartDragBetweenTabs(1, 2),
      WaitForState(kTabOrderPoller, URLs({
                                        TabGroupURLs({
                                            url::kAboutBlankURL,
                                        }),
                                        chrome::kChromeUISettingsURL,
                                        chrome::kChromeUIBookmarksURL,
                                    })),
      ReleaseMouse(), Do([&]() {
        ASSERT_EQ(3, tab_strip_model->count());
        EXPECT_EQ(GURL(url::kAboutBlankURL),
                  tab_strip_model->GetWebContentsAt(0)->GetURL());
        EXPECT_EQ(GURL(chrome::kChromeUISettingsURL),
                  tab_strip_model->GetWebContentsAt(1)->GetURL());
        EXPECT_EQ(GURL(chrome::kChromeUIBookmarksURL),
                  tab_strip_model->GetWebContentsAt(2)->GetURL());
      }));
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragOutOfAndIntoGroup) {
  TestDragOutOfAndIntoGroup();
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragTabBetweenTwoGroups) {
#if BUILDFLAG(IS_OZONE)
  if (ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Incremental dragging times out on Wayland Mutter";
  }
#endif

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFourthTab);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      AddInstrumentedTab(kFourthTab, GURL(chrome::kChromeUIVersionURL), 3),
      AddTabsToNewGroup({0, 1}), AddTabsToNewGroup({2, 3}),
      CheckResult([&]() { return GetTabOrder(tab_strip_model).Run(); },
                  URLs({
                      TabGroupURLs({
                          url::kAboutBlankURL,
                          chrome::kChromeUIBookmarksURL,
                      }),
                      TabGroupURLs({
                          chrome::kChromeUISettingsURL,
                          chrome::kChromeUIVersionURL,
                      }),
                  })),
      // Start dragging tab 1 inside Group 0 into the unpinned container between
      // Group 0 and Group 1, then into Group 1.
      StartDragAtTab(1),
      DragToContainerIncrementally(
          base::BindLambdaForTesting([this]() -> DraggedTabsContainer* {
            return GetUnpinnedContainer();
          }),
          TrailingStep()),
      CheckResult([&]() { return GetTabOrder(tab_strip_model).Run(); },
                  URLs({
                      TabGroupURLs({
                          url::kAboutBlankURL,
                      }),
                      chrome::kChromeUIBookmarksURL,
                      TabGroupURLs({
                          chrome::kChromeUISettingsURL,
                          chrome::kChromeUIVersionURL,
                      }),
                  })),
      DragToContainerIncrementally(
          base::BindLambdaForTesting([this]() -> DraggedTabsContainer* {
            return GetTabGroupViewAt(1);
          }),
          TrailingStep()),
      CheckResult([&]() { return GetTabOrder(tab_strip_model).Run(); },
                  URLs({
                      TabGroupURLs({
                          url::kAboutBlankURL,
                      }),
                      TabGroupURLs({
                          chrome::kChromeUIBookmarksURL,
                          chrome::kChromeUISettingsURL,
                          chrome::kChromeUIVersionURL,
                      }),
                  })),
      // Drag tab 1 back out of Group 1 into the unpinned container between the
      // two groups, and then back into Group 0.
      DragToContainerIncrementally(
          base::BindLambdaForTesting([this]() -> DraggedTabsContainer* {
            return GetUnpinnedContainer();
          }),
          LeadingStep()),
      CheckResult([&]() { return GetTabOrder(tab_strip_model).Run(); },
                  URLs({
                      TabGroupURLs({
                          url::kAboutBlankURL,
                      }),
                      chrome::kChromeUIBookmarksURL,
                      TabGroupURLs({
                          chrome::kChromeUISettingsURL,
                          chrome::kChromeUIVersionURL,
                      }),
                  })),
      DragToContainerIncrementally(
          base::BindLambdaForTesting([this]() -> DraggedTabsContainer* {
            return GetTabGroupViewAt(0);
          }),
          LeadingStep()),
      CheckResult([&]() { return GetTabOrder(tab_strip_model).Run(); },
                  URLs({
                      TabGroupURLs({
                          url::kAboutBlankURL,
                          chrome::kChromeUIBookmarksURL,
                      }),
                      TabGroupURLs({
                          chrome::kChromeUISettingsURL,
                          chrome::kChromeUIVersionURL,
                      }),
                  })),
      ReleaseMouse(), PollState(kDragStatePoller, GetDragActive()),
      WaitForState(kDragStatePoller, false));
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragMultiplePinnedTabsWithinContainer) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFourthTab);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      AddInstrumentedTab(kFourthTab, GURL(chrome::kChromeUIVersionURL), 3),
      PinTabAt(0), PinTabAt(1), PinTabAt(2), PinTabAt(3),
      PollState(kPinnedTabOrderPoller, GetPinnedTabOrder(tab_strip_model)),
      WaitForState(kPinnedTabOrderPoller, PinnedURLs({
                                              url::kAboutBlankURL,
                                              chrome::kChromeUIBookmarksURL,
                                              chrome::kChromeUISettingsURL,
                                              chrome::kChromeUIVersionURL,
                                          })),

      SelectTabAt(2), Log("Check tab 3 selected"),
      CheckResult(
          [this]() { return browser()->GetTabStripModel()->IsTabSelected(3); },
          true),
      Log("Check tab 2 selected"),
      CheckResult(
          [this]() { return browser()->GetTabStripModel()->IsTabSelected(2); },
          true),
      StartDragBetweenTabs(3, 0),
      WaitForState(kPinnedTabOrderPoller, PinnedURLs({
                                              chrome::kChromeUISettingsURL,
                                              chrome::kChromeUIVersionURL,
                                              url::kAboutBlankURL,
                                              chrome::kChromeUIBookmarksURL,
                                          })),
      ContinueDragToTab(2),
      WaitForState(kPinnedTabOrderPoller, PinnedURLs({
                                              url::kAboutBlankURL,
                                              chrome::kChromeUISettingsURL,
                                              chrome::kChromeUIVersionURL,
                                              chrome::kChromeUIBookmarksURL,
                                          })),
      ReleaseMouse());
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragSplitWithinPinnedContainer) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFourthTab);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      AddInstrumentedTab(kFourthTab, GURL(chrome::kChromeUIVersionURL), 3),
      PinTabAt(0), PinTabAt(1), PinTabAt(2), PinTabAt(3),
      AddTabsToNewSplit(2, 3), StartDragBetweenTabs(3, 0),
      PollState(kPinnedTabOrderPoller, GetPinnedTabOrder(tab_strip_model)),
      WaitForState(kPinnedTabOrderPoller, PinnedURLs({
                                              chrome::kChromeUISettingsURL,
                                              chrome::kChromeUIVersionURL,
                                              url::kAboutBlankURL,
                                              chrome::kChromeUIBookmarksURL,
                                          })),
      ContinueDragToTab(2),
      WaitForState(kPinnedTabOrderPoller, PinnedURLs({
                                              url::kAboutBlankURL,
                                              chrome::kChromeUISettingsURL,
                                              chrome::kChromeUIVersionURL,
                                              chrome::kChromeUIBookmarksURL,
                                          })),
      ReleaseMouse());
}

IN_PROC_BROWSER_TEST_P(TabDragTest,
                       DragFromPinnedToUnpinnedContainerNotAllowed) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      PinTabAt(0),

      // Drag the detached pinned tab over the first unpinned tab - nothing
      // should happen.
      StartDragBetweenTabs(0, 1), PollState(kDragStatePoller, GetDragActive()),
      WaitForState(kDragStatePoller, true),
      PollState(kPinnedTabOrderPoller, GetPinnedTabOrder(tab_strip_model)),
      PollState(kTabOrderPoller, GetTabOrder(tab_strip_model)),
      WaitForState(kPinnedTabOrderPoller, PinnedURLs({url::kAboutBlankURL})),
      WaitForState(kTabOrderPoller, URLs({
                                        url::kAboutBlankURL,
                                        chrome::kChromeUIBookmarksURL,
                                        chrome::kChromeUISettingsURL,
                                    })),
      ReleaseMouse(),

      WaitForState(kPinnedTabOrderPoller, PinnedURLs({url::kAboutBlankURL})),
      WaitForState(kTabOrderPoller, URLs({
                                        url::kAboutBlankURL,
                                        chrome::kChromeUIBookmarksURL,
                                        chrome::kChromeUISettingsURL,
                                    })));
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragGroupHeader) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFourthTab);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      AddInstrumentedTab(kFourthTab, GURL(chrome::kChromeUIVersionURL), 3),
      AddTabsToNewGroup({1, 2}),
      PollState(kTabOrderPoller, GetTabOrder(tab_strip_model)),
      WaitForState(kTabOrderPoller,
                   URLs({url::kAboutBlankURL,
                         TabGroupURLs({chrome::kChromeUIBookmarksURL,
                                       chrome::kChromeUISettingsURL}),
                         chrome::kChromeUIVersionURL})),

      StartDragFromGroupToTab(0, 0),
      CheckResult(
          [&]() {
            TabStripModel* model = browser()->GetTabStripModel();
            std::vector<tab_groups::TabGroupId> groups =
                model->group_model()->ListTabGroups();
            if (groups.empty()) {
              return false;
            }
            return model->group_model()
                ->GetTabGroup(groups[0])
                ->visual_data()
                ->is_collapsed();
          },
          true),
      WaitForState(kTabOrderPoller,
                   URLs({TabGroupURLs({chrome::kChromeUIBookmarksURL,
                                       chrome::kChromeUISettingsURL}),
                         url::kAboutBlankURL, chrome::kChromeUIVersionURL})),

      ContinueDragToTab(3),
      WaitForState(kTabOrderPoller,
                   URLs({url::kAboutBlankURL, chrome::kChromeUIVersionURL,
                         TabGroupURLs({chrome::kChromeUIBookmarksURL,
                                       chrome::kChromeUISettingsURL})})),
      ReleaseMouse(),
      CheckResult(
          [&]() {
            TabStripModel* model = browser()->GetTabStripModel();
            std::vector<tab_groups::TabGroupId> groups =
                model->group_model()->ListTabGroups();
            if (groups.empty()) {
              return false;
            }
            return !model->group_model()
                        ->GetTabGroup(groups[0])
                        ->visual_data()
                        ->is_collapsed();
          },
          true));
}

class TabDragFocusModeTest : public TabDragTest {
 public:
  const std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures()
      override {
    auto enabled = TabDragTest::GetEnabledFeatures();
    enabled.push_back({features::kTabGroupsFocusing, {}});
    enabled.push_back({features::kNonGroupFocus, {}});
    return enabled;
  }
};

IN_PROC_BROWSER_TEST_P(TabDragFocusModeTest,
                       DragGroupHeaderInFocusModeDoesNotMoveGroup) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFourthTab);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  const char kGroupToDragFrom[] = "Group to drag";
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      AddInstrumentedTab(kFourthTab, GURL(chrome::kChromeUIVersionURL), 3),
      AddTabsToNewGroup({1, 2}),
      PollState(kTabOrderPoller, GetTabOrder(tab_strip_model)),
      WaitForState(kTabOrderPoller,
                   URLs({url::kAboutBlankURL,
                         TabGroupURLs({chrome::kChromeUIBookmarksURL,
                                       chrome::kChromeUISettingsURL}),
                         chrome::kChromeUIVersionURL})),

      Do([&]() {
        const std::vector<tab_groups::TabGroupId> groups =
            tab_strip_model->group_model()->ListTabGroups();
        ASSERT_EQ(1u, groups.size());
        tab_strip_model->EnterFocusMode(groups[0]);
      }),

      NameDescendantViewByType<TabGroupHeaderView>(kBrowserViewElementId,
                                                   kGroupToDragFrom, 0),
      MoveMouseTo(kGroupToDragFrom),
      DragMouseTo(kNewTabButtonElementId, CenterPoint(), /*release=*/false),
      RunScheduledLayout(),
      CheckResult(
          [&]() {
            const std::vector<tab_groups::TabGroupId> groups =
                tab_strip_model->group_model()->ListTabGroups();
            return !groups.empty() && !tab_strip_model->group_model()
                                           ->GetTabGroup(groups[0])
                                           ->visual_data()
                                           ->is_collapsed();
          },
          true),
      CheckResult([&]() { return tab_strip_model->selection_model().size(); },
                  1u),
      ReleaseMouse(),
      CheckResult(
          [&]() {
            const std::vector<tab_groups::TabGroupId> groups =
                tab_strip_model->group_model()->ListTabGroups();
            return !groups.empty() && !tab_strip_model->group_model()
                                           ->GetTabGroup(groups[0])
                                           ->visual_data()
                                           ->is_collapsed();
          },
          true),
      CheckResult([&]() { return tab_strip_model->selection_model().size(); },
                  1u),

      CheckResult([&]() { return GetTabOrder(tab_strip_model).Run(); },
                  URLs({url::kAboutBlankURL,
                        TabGroupURLs({chrome::kChromeUIBookmarksURL,
                                      chrome::kChromeUISettingsURL}),
                        chrome::kChromeUIVersionURL})));
}

// In focus mode the focused group owns the drag, so the group's preferred
// size along the main axis must expand to the dragged views' trailing edge.
// This is what lets parent layouts (and, horizontally, the new tab button)
// follow the dragged tab.
IN_PROC_BROWSER_TEST_P(TabDragFocusModeTest,
                       FocusedGroupExpandsToDraggedTabTrailingEdge) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  int group_main_size_before = 0;
  int new_tab_button_x_before = 0;
  const gfx::Vector2d drag_offset = is_horizontal()
                                        ? gfx::Vector2d(is_rtl() ? -80 : 80, 0)
                                        : gfx::Vector2d(0, 80);
  const auto main_size = [this](const gfx::Size& size) {
    return is_horizontal() ? size.width() : size.height();
  };
  const auto trailing_edge = [this](const TabGroupView* group_view,
                                    const gfx::Rect& rect) {
    if (!is_horizontal()) {
      return rect.bottom();
    }
    return is_rtl() ? group_view->GetMirroredXForRect(rect) + rect.width()
                    : rect.right();
  };

  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      AddTabsToNewGroup({1, 2}), Do([&]() {
        const std::vector<tab_groups::TabGroupId> groups =
            tab_strip_model->group_model()->ListTabGroups();
        ASSERT_EQ(1u, groups.size());
        tab_strip_model->EnterFocusMode(groups[0]);
        views::test::RunScheduledLayout(&GetBrowserView());
      }),
      Do([&]() {
        TabGroupView* group_view = GetTabGroupViewAt(0);
        ASSERT_NE(nullptr, group_view);
        ASSERT_TRUE(group_view->IsGroupFocused());
        group_main_size_before = main_size(group_view->GetPreferredSize({}));
      }),
      If([this]() { return is_horizontal(); },
         Then(WithView(kNewTabButtonElementId,
                       [&](views::View* button) {
                         new_tab_button_x_before =
                             button->GetBoundsInScreen().x();
                       }))),
      PollState(kDragStatePoller, GetDragActive()),
      // Drag the trailing tab of the focused group further toward the trailing
      // edge of the tab strip.
      StartDragTabByOffset(2, drag_offset),
      WaitForState(kDragStatePoller, true), RunScheduledLayout(), Do([&]() {
        TabGroupView* group_view = GetTabGroupViewAt(0);
        ASSERT_NE(nullptr, group_view);
        ASSERT_TRUE(group_view->IsHandlingDrag());
        const int dragged_trailing_edge =
            trailing_edge(group_view, group_view->GetDraggingViewsBounds());
        const int group_main_size = main_size(group_view->GetPreferredSize({}));
        EXPECT_GE(group_main_size, dragged_trailing_edge);
        EXPECT_GT(group_main_size, group_main_size_before);
      }),
      If([this]() { return is_horizontal(); },
         Then(CheckView(
             kNewTabButtonElementId,
             [&](views::View* button) {
               const int new_tab_button_x = button->GetBoundsInScreen().x();
               return is_rtl() ? new_tab_button_x < new_tab_button_x_before
                               : new_tab_button_x > new_tab_button_x_before;
             }))),
      ReleaseMouse(), WaitForState(kDragStatePoller, false));
}

// Dragging the sole tab of an ephemeral focused group along the strip and then
// out of the strip detaches it ungrouped into a new window and exits focus
// mode.
IN_PROC_BROWSER_TEST_P(TabDragFocusModeTest,
                       DetachSingleFocusedEphemeralTabIntoNewWindow) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  // Drag slightly along the strip first so the in-strip container drag handler
  // runs before detaching into a new window.
  const gfx::Vector2d drag_offset = is_horizontal()
                                        ? gfx::Vector2d(is_rtl() ? -40 : 40, 0)
                                        : gfx::Vector2d(0, 40);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      Do([&]() {
        const tab_groups::TabGroupId group =
            tab_strip_model->EnterFocusMode(std::vector<int>{1});
        ASSERT_EQ(tab_strip_model->GetFocusedGroup(), group);
        ASSERT_TRUE(tab_strip_model->IsEphemeralTabGroup(group));
        views::test::RunScheduledLayout(&GetBrowserView());
      }),
      PollState(kBrowserCountPoller, GetBrowserCount()),
      PollState(kDragStatePoller, GetDragActive()),
      StartDragTabByOffset(1, drag_offset),
      WaitForState(kDragStatePoller, true), MoveMouseOutOfTabstrip(),
      WaitForState(kBrowserCountPoller, 2u), WaitForDetachedWindowVisible(),
      ReleaseMouseAsync(), WaitForState(kDragStatePoller, false), Do([&]() {
        EXPECT_EQ(2, tab_strip_model->count());
        EXPECT_EQ(std::nullopt, tab_strip_model->GetFocusedGroup());
        EXPECT_TRUE(tab_strip_model->group_model()->ListTabGroups().empty());

        TabStripModel* const new_model = GetLatestBrowser().GetTabStripModel();
        EXPECT_EQ(1, new_model->count());
        EXPECT_EQ(GURL(chrome::kChromeUIBookmarksURL),
                  new_model->GetWebContentsAt(0)->GetURL());
        EXPECT_EQ(std::nullopt, new_model->GetTabGroupForTab(0));
        EXPECT_TRUE(new_model->group_model()->ListTabGroups().empty());
      }));
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragCollapsedGroupStaysCollapsed) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFourthTab);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      AddInstrumentedTab(kFourthTab, GURL(chrome::kChromeUIVersionURL), 3),
      AddTabsToNewGroup({0, 1}), CollapseGroup(0), Do([&]() {
        std::vector<tab_groups::TabGroupId> groups =
            tab_strip_model->group_model()->ListTabGroups();
        ASSERT_EQ(1u, groups.size());
        EXPECT_TRUE(tab_strip_model->group_model()
                        ->GetTabGroup(groups[0])
                        ->visual_data()
                        ->is_collapsed());
      }),
      StartDragFromGroupToTab(0, 2),
      PollState(kDragStatePoller, GetDragActive()),
      WaitForState(kDragStatePoller, true),
      // Dragging a collapsed group should keep it collapsed.
      Do([&]() {
        std::vector<tab_groups::TabGroupId> groups =
            tab_strip_model->group_model()->ListTabGroups();
        ASSERT_EQ(1u, groups.size());
        EXPECT_TRUE(tab_strip_model->group_model()
                        ->GetTabGroup(groups[0])
                        ->visual_data()
                        ->is_collapsed());
      }),
      ReleaseMouse());
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragCollapsedGroupOverExpandedGroup) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFourthTab);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      AddInstrumentedTab(kFourthTab, GURL(chrome::kChromeUIVersionURL), 3),
      AddTabsToNewGroup({0, 1}), AddTabsToNewGroup({2}), CollapseGroup(1),
      Do([&]() {
        std::vector<tab_groups::TabGroupId> groups =
            tab_strip_model->group_model()->ListTabGroups();
        ASSERT_EQ(2u, groups.size());
        EXPECT_TRUE(tab_strip_model->group_model()
                        ->GetTabGroup(groups[1])
                        ->visual_data()
                        ->is_collapsed());
      }),
      PollState(kTabOrderPoller, GetTabOrder(tab_strip_model)),
      WaitForState(kTabOrderPoller,
                   URLs({TabGroupURLs({url::kAboutBlankURL,
                                       chrome::kChromeUIBookmarksURL}),
                         TabGroupURLs({chrome::kChromeUISettingsURL}),
                         chrome::kChromeUIVersionURL})),

      StartDragFromGroupToTab(1, 0),
      PollState(kDragStatePoller, GetDragActive()),
      WaitForState(kDragStatePoller, true),
      WaitForState(kTabOrderPoller,
                   URLs({TabGroupURLs({chrome::kChromeUISettingsURL}),
                         TabGroupURLs({url::kAboutBlankURL,
                                       chrome::kChromeUIBookmarksURL}),
                         chrome::kChromeUIVersionURL})),
      ReleaseMouse());
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragToScroll) {
  const char kScrollViewName[] = "Scroll View";
  const char kTabToDragName[] = "Tab to drag";

  RunTestSequence(
      // Add enough tabs to overflow and ensure the first one is active so we
      // start at the top/leading edge.
      Do([this]() {
        AddHiddenTabsUntilScrolling(/*extra_tabs=*/2);
        tab_strip_model()->ActivateTabAt(
            0, TabStripUserGestureDetails(
                   TabStripUserGestureDetails::GestureType::kOther));
      }),
      RunScheduledLayout(), NameScrollView(kScrollViewName),
      PollState(kScrollOffsetPoller, GetScrollOffset()),
      WaitForState(kScrollOffsetPoller, 0),

      // Start dragging the second (inactive) tab so the click at CenterPoint()
      // does not hit the centered close button on the active tab in horizontal
      // mode.
      NameTabViewAt(kTabToDragName, 1), MoveMouseTo(kTabToDragName),
      DragMouseTo(
          kScrollViewName,
          base::BindOnce(
              [](bool is_horizontal, bool is_rtl, ui::TrackedElement* element) {
                const gfx::Rect bounds = element->GetScreenBounds();
                if (!is_horizontal) {
                  return gfx::Point(bounds.CenterPoint().x(),
                                    bounds.bottom() - 1);
                }
                return gfx::Point(is_rtl ? bounds.x() + 1 : bounds.right() - 1,
                                  bounds.CenterPoint().y());
              },
              is_horizontal(), is_rtl()),
          /*release=*/false),

      // Wait for scroll offset to increase.
      WaitForState(kScrollOffsetPoller, testing::Gt(0)),

      // Move mouse to the leading edge of the scroll view to trigger scrolling
      // back/up.
      MoveMouseTo(
          kScrollViewName,
          base::BindOnce(
              [](bool is_horizontal, bool is_rtl, ui::TrackedElement* element) {
                const gfx::Rect bounds = element->GetScreenBounds();
                if (!is_horizontal) {
                  return gfx::Point(bounds.CenterPoint().x(), bounds.y() + 1);
                }
                return gfx::Point(is_rtl ? bounds.right() - 1 : bounds.x() + 1,
                                  bounds.CenterPoint().y());
              },
              is_horizontal(), is_rtl())),

      // Wait for scroll offset to decrease back to 0.
      WaitForState(kScrollOffsetPoller, 0),

      ReleaseMouse());
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragToDetachIntoNewWindow) {
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      PollState(kBrowserCountPoller, GetBrowserCount()),
      PollState(kDragStatePoller, GetDragActive()),
      NameTabViewAt("Tab to drag", 1), MoveMouseTo("Tab to drag"),
      ClickMouse(ui_controls::MouseButton::LEFT, /*release=*/false),
      MoveMouseOutOfTabstrip(), WaitForState(kBrowserCountPoller, 2u),
      WaitForDetachedWindowVisible(), ReleaseMouse(),
      WaitForState(kDragStatePoller, false),
      CheckResult(
          []() { return GetLatestBrowser().GetTabStripModel()->count(); }, 1),
      CheckResult(
          []() {
            return GetLatestBrowser()
                .GetTabStripModel()
                ->GetWebContentsAt(0)
                ->GetURL();
          },
          GURL(chrome::kChromeUIBookmarksURL)),
      CheckResult([this]() { return browser()->GetTabStripModel()->count(); },
                  2));
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragToDetachThenCancel) {
  if (!GetBrowserView().GetWidget()->IsMoveLoopSupported()) {
    GTEST_SKIP() << "Not relevant for fallback tab dragging";
  }
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      PollState(kBrowserCountPoller, GetBrowserCount()),
      PollState(kDragStatePoller, GetDragActive()),
      NameTabViewAt("Tab to drag", 1), MoveMouseTo("Tab to drag"),
      ClickMouse(ui_controls::MouseButton::LEFT, /*release=*/false),
      MoveMouseOutOfTabstrip(), WaitForState(kBrowserCountPoller, 2u),
      WaitForDetachedWindowVisible(), PressEscAsync(),
      WaitForState(kBrowserCountPoller, 1u),
      WaitForState(kDragStatePoller, false),
      CheckResult([this]() { return browser()->GetTabStripModel()->count(); },
                  3),
      CheckResult(
          [this]() {
            return browser()->GetTabStripModel()->GetWebContentsAt(1)->GetURL();
          },
          GURL(chrome::kChromeUIBookmarksURL)));
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DragToDetachThenReattach) {
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      PollState(kBrowserCountPoller, GetBrowserCount()),
      PollState(kDragStatePoller, GetDragActive()),
      NameTabViewAt("Tab to drag", 2), MoveMouseTo("Tab to drag"),
      ClickMouse(ui_controls::MouseButton::LEFT, /*release=*/false),
      MoveMouseOutOfTabstrip(), WaitForState(kBrowserCountPoller, 2u),
      WaitForDetachedWindowVisible(), NameTabViewAt("Target tab", 1),
      MoveMouseTo("Target tab", base::BindOnce([](ui::TrackedElement* element) {
                    return element->GetScreenBounds().CenterPoint() +
                           gfx::Vector2d(0, -5);
                  })),
      WaitForState(kBrowserCountPoller, 1u), ReleaseMouse(),
      WaitForState(kDragStatePoller, false),
      CheckResult([this]() { return browser()->GetTabStripModel()->count(); },
                  3));
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DetachMultipleTabs) {
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      PollState(kBrowserCountPoller, GetBrowserCount()),
      PollState(kDragStatePoller, GetDragActive()), SelectTabAt(1),
      CheckResult(
          [this]() { return browser()->GetTabStripModel()->IsTabSelected(1); },
          true),
      CheckResult(
          [this]() { return browser()->GetTabStripModel()->IsTabSelected(2); },
          true),
      NameTabViewAt("Tab to drag", 1), MoveMouseTo("Tab to drag"),
      ClickMouse(ui_controls::MouseButton::LEFT, /*release=*/false),
      MoveMouseOutOfTabstrip(), WaitForState(kBrowserCountPoller, 2u),
      WaitForDetachedWindowVisible(), ReleaseMouse(),
      WaitForState(kDragStatePoller, false),
      CheckResult(
          []() { return GetLatestBrowser().GetTabStripModel()->count(); }, 2),
      CheckResult(
          []() {
            return GetLatestBrowser()
                .GetTabStripModel()
                ->GetWebContentsAt(0)
                ->GetURL();
          },
          GURL(chrome::kChromeUIBookmarksURL)),
      CheckResult(
          []() {
            return GetLatestBrowser()
                .GetTabStripModel()
                ->GetWebContentsAt(1)
                ->GetURL();
          },
          GURL(chrome::kChromeUISettingsURL)),
      CheckResult([this]() { return browser()->GetTabStripModel()->count(); },
                  1));
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DetachPinnedTab) {
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      PollState(kBrowserCountPoller, GetBrowserCount()),
      PollState(kDragStatePoller, GetDragActive()), PinTabAt(0), PinTabAt(1),
      NameTabViewAt("Tab to drag", 1), MoveMouseTo("Tab to drag"),
      ClickMouse(ui_controls::MouseButton::LEFT, /*release=*/false),
      MoveMouseOutOfTabstrip(), WaitForState(kBrowserCountPoller, 2u),
      WaitForDetachedWindowVisible(), ReleaseMouse(),
      WaitForState(kDragStatePoller, false),
      CheckResult(
          []() {
            return GetLatestBrowser()
                .GetTabStripModel()
                ->GetWebContentsAt(0)
                ->GetURL();
          },
          GURL(chrome::kChromeUIBookmarksURL)),
      CheckResult([this]() { return browser()->GetTabStripModel()->count(); },
                  2));
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DetachTabPreservesActiveTab) {
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      PollState(kBrowserCountPoller, GetBrowserCount()),
      PollState(kDragStatePoller, GetDragActive()), Do([this]() {
        browser()->GetTabStripModel()->ActivateTabAt(
            0, TabStripUserGestureDetails(
                   TabStripUserGestureDetails::GestureType::kOther));
      }),
      CheckResult(
          [this]() { return browser()->GetTabStripModel()->active_index(); },
          0),
      NameTabViewAt("Tab to drag", 2), MoveMouseTo("Tab to drag"),
      ClickMouse(ui_controls::MouseButton::LEFT, /*release=*/false),
      MoveMouseOutOfTabstrip(), WaitForState(kBrowserCountPoller, 2u),
      WaitForDetachedWindowVisible(), ReleaseMouse(),
      WaitForState(kDragStatePoller, false),
      CheckResult(
          [this]() { return browser()->GetTabStripModel()->active_index(); },
          0),
      CheckResult([this]() { return browser()->GetTabStripModel()->count(); },
                  2));
}

IN_PROC_BROWSER_TEST_P(TabDragTest, DetachCollapsedGroupIntoNewWindow) {
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      AddTabsToNewGroup({0, 1}), CollapseGroup(0),
      CheckResult(
          [this]() {
            TabStripModel* model = browser()->GetTabStripModel();
            std::vector<tab_groups::TabGroupId> groups =
                model->group_model()->ListTabGroups();
            return groups.size() == 1 && model->IsGroupCollapsed(groups[0]);
          },
          true),
      PollState(kBrowserCountPoller, GetBrowserCount()),
      PollState(kDragStatePoller, GetDragActive()),
      NameDescendantViewByType<TabGroupHeaderView>(kBrowserViewElementId,
                                                   "Group to drag", 0),
      MoveMouseTo("Group to drag"),
      ClickMouse(ui_controls::MouseButton::LEFT, /*release=*/false),
      MoveMouseOutOfTabstrip(), WaitForState(kBrowserCountPoller, 2u),
      WaitForDetachedWindowVisible(), ReleaseMouse(),
      WaitForState(kDragStatePoller, false),
      CheckResult(
          []() { return GetLatestBrowser().GetTabStripModel()->count(); }, 2),
      CheckResult(
          []() {
            TabStripModel* model = GetLatestBrowser().GetTabStripModel();
            std::vector<tab_groups::TabGroupId> groups =
                model->group_model()->ListTabGroups();
            return groups.size() == 1 && !model->IsGroupCollapsed(groups[0]);
          },
          true),
      CheckResult([this]() { return browser()->GetTabStripModel()->count(); },
                  1));
}

// TODO(crbug.com/490650365): Add regression test once detach tests are working.

class VerticalTabDragTest : public TabDragTestBase,
                            public testing::WithParamInterface<bool> {
 public:
  TabStripOrientation orientation() const override {
    return TabStripOrientation::kVertical;
  }
  bool is_rtl() const override { return GetParam(); }
};

IN_PROC_BROWSER_TEST_P(VerticalTabDragTest, DragTabMaintainsHorizontalPadding) {
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      StartDragBetweenTabs(1, 0), PollState(kDragStatePoller, GetDragActive()),
      WaitForState(kDragStatePoller, true), Do([&]() {
        views::View* tab0 = GetTabViewAt(0);
        views::View* tab1 = GetTabViewAt(1);
        ASSERT_TRUE(tab0 && tab1);
        // The dragged tab should maintain the same horizontal alignment/padding
        // as other tabs in the vertical container.
        EXPECT_EQ(tab1->GetBoundsInScreen().x(), tab0->GetBoundsInScreen().x());
        EXPECT_EQ(tab1->GetTransform().To2dTranslation().x(), 0);
      }),
      ReleaseMouse(), WaitForState(kDragStatePoller, false));
}

IN_PROC_BROWSER_TEST_P(VerticalTabDragTest,
                       DragToDetachIntoNewWindowWithVerticalTabsState) {
  const int kInitialWidth = 250;
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      Do([this]() {
        vertical_tab_strip_state_controller()->RequestCollapse(true);
        vertical_tab_strip_state_controller()->SetUncollapsedWidth(
            kInitialWidth);
      }),
      RunScheduledLayout(), PollState(kBrowserCountPoller, GetBrowserCount()),
      PollState(kDragStatePoller, GetDragActive()),
      NameTabViewAt("Tab to drag", 1), MoveMouseTo("Tab to drag"),
      ClickMouse(ui_controls::MouseButton::LEFT, /*release=*/false),
      MoveMouseOutOfTabstrip(), WaitForState(kBrowserCountPoller, 2u),
      WaitForDetachedWindowVisible(), ReleaseMouse(),
      WaitForState(kDragStatePoller, false), Do([this, kInitialWidth]() {
        BrowserWindowInterface& new_browser = GetLatestBrowser();
        auto* controller =
            tabs::VerticalTabStripStateController::From(&new_browser);
        ASSERT_NE(nullptr, controller);
        EXPECT_TRUE(controller->IsCollapsed());
        EXPECT_EQ(kInitialWidth, controller->GetUncollapsedWidth());
        EXPECT_EQ(1, new_browser.GetTabStripModel()->count());
        EXPECT_EQ(2, browser()->GetTabStripModel()->count());
      }));
}

class HorizontalTabDragTest : public TabDragTestBase,
                              public testing::WithParamInterface<bool> {
 public:
  TabStripOrientation orientation() const override {
    return TabStripOrientation::kHorizontal;
  }
  bool is_rtl() const override { return GetParam(); }

 protected:
  void DispatchGestureToView(views::View* view,
                             const ui::GestureEventDetails& details) {
    gfx::Point point_in_widget = view->GetLocalBounds().CenterPoint();
    views::View::ConvertPointToWidget(view, &point_in_widget);
    ui::GestureEvent event(point_in_widget.x(), point_in_widget.y(), 0,
                           ui::EventTimeForNow(), details);
    GetBrowserView().GetWidget()->OnGestureEvent(&event);
  }

  auto ReleaseAndVerifyDetachedTabExpands(const gfx::Rect& initial_tab_bounds) {
    return Steps(ReleaseMouseAsync(), WaitForState(kDragStatePoller, false),
                 Do([this, &initial_tab_bounds]() {
                   views::View* detached_tab = GetDetachedTabView();
                   ASSERT_TRUE(detached_tab);

                   // The tab expands to its standard width at the start of the
                   // tab strip.
                   EXPECT_EQ(detached_tab->bounds().x(), 0);
                   EXPECT_GT(detached_tab->bounds().width(),
                             initial_tab_bounds.width());
                 }));
  }

  void TestDragMultipleCompressedTabsOutOfAndIntoGroup() {
#if BUILDFLAG(IS_OZONE)
    if (ui::OzonePlatform::RunningOnWaylandForTest()) {
      GTEST_SKIP() << "Incremental dragging times out on Wayland Mutter";
    }
#endif

    TabStripModel* tab_strip_model = browser()->GetTabStripModel();
    ASSERT_NE(nullptr, tab_strip_model);
    const int leading_step = LeadingStep();
    const int trailing_step = TrailingStep();
    std::optional<tab_groups::TabGroupId> group_id;
    tabs::TabInterface* tab0 = nullptr;
    tabs::TabInterface* tab1 = nullptr;
    tabs::TabInterface* tab2 = nullptr;
    tabs::TabInterface* tab3 = nullptr;

    RunTestSequence(
        Do([&]() {
          AddTabsUntilScrolling();
          group_id = tab_strip_model->AddToNewGroup({0, 1, 2, 3});
          RemoveTabsUntilNotScrolling();
          tab0 = tab_strip_model->GetTabAtIndex(0);
          tab1 = tab_strip_model->GetTabAtIndex(1);
          tab2 = tab_strip_model->GetTabAtIndex(2);
          tab3 = tab_strip_model->GetTabAtIndex(3);
        }),
        // Drag the first 3 tabs to the left out of the group (using the middle
        // tab), then back into the group.
        SelectTabsInRange(0, 2), StartDragAtTab(1),
        DragToContainerIncrementally(
            base::BindLambdaForTesting([this]() -> DraggedTabsContainer* {
              return GetUnpinnedContainer();
            }),
            /*step=*/leading_step),
        Do([&]() {
          EXPECT_EQ(0, tab_strip_model->GetIndexOfTab(tab0));
          EXPECT_EQ(1, tab_strip_model->GetIndexOfTab(tab1));
          EXPECT_EQ(2, tab_strip_model->GetIndexOfTab(tab2));
          EXPECT_EQ(3, tab_strip_model->GetIndexOfTab(tab3));
          EXPECT_EQ(std::nullopt, tab0->GetGroup());
          EXPECT_EQ(std::nullopt, tab1->GetGroup());
          EXPECT_EQ(std::nullopt, tab2->GetGroup());
          EXPECT_EQ(group_id, tab3->GetGroup());
        }),
        DragToContainerIncrementally(
            base::BindLambdaForTesting([this]() -> DraggedTabsContainer* {
              return GetTabGroupViewAt(0);
            }),
            /*step=*/trailing_step),
        Do([&]() {
          EXPECT_EQ(0, tab_strip_model->GetIndexOfTab(tab0));
          EXPECT_EQ(1, tab_strip_model->GetIndexOfTab(tab1));
          EXPECT_EQ(2, tab_strip_model->GetIndexOfTab(tab2));
          EXPECT_EQ(3, tab_strip_model->GetIndexOfTab(tab3));
          EXPECT_EQ(group_id, tab0->GetGroup());
          EXPECT_EQ(group_id, tab1->GetGroup());
          EXPECT_EQ(group_id, tab2->GetGroup());
          EXPECT_EQ(group_id, tab3->GetGroup());
        }),
        ReleaseMouse(), PollState(kDragStatePoller, GetDragActive()),
        WaitForState(kDragStatePoller, false),
        StopObservingState(kDragStatePoller),

        // Drag the last 3 tabs to the right out of the group (using the middle
        // tab), then back into the group.
        SelectTabsInRange(1, 3), StartDragAtTab(2),
        DragToContainerIncrementally(
            base::BindLambdaForTesting([this]() -> DraggedTabsContainer* {
              return GetUnpinnedContainer();
            }),
            /*step=*/trailing_step),
        Do([&]() {
          EXPECT_EQ(0, tab_strip_model->GetIndexOfTab(tab0));
          EXPECT_EQ(group_id, tab0->GetGroup());
          EXPECT_EQ(std::nullopt, tab1->GetGroup());
          EXPECT_EQ(std::nullopt, tab2->GetGroup());
          EXPECT_EQ(std::nullopt, tab3->GetGroup());
        }),
        DragToContainerIncrementally(
            base::BindLambdaForTesting([this]() -> DraggedTabsContainer* {
              return GetTabGroupViewAt(0);
            }),
            /*step=*/leading_step),
        Do([&]() {
          EXPECT_EQ(0, tab_strip_model->GetIndexOfTab(tab0));
          EXPECT_EQ(1, tab_strip_model->GetIndexOfTab(tab1));
          EXPECT_EQ(2, tab_strip_model->GetIndexOfTab(tab2));
          EXPECT_EQ(3, tab_strip_model->GetIndexOfTab(tab3));
          EXPECT_EQ(group_id, tab0->GetGroup());
          EXPECT_EQ(group_id, tab1->GetGroup());
          EXPECT_EQ(group_id, tab2->GetGroup());
          EXPECT_EQ(group_id, tab3->GetGroup());
        }),
        ReleaseMouse(), PollState(kDragStatePoller, GetDragActive()),
        WaitForState(kDragStatePoller, false));
  }

  void TestDragMultipleCompressedTabsBetweenTwoGroups() {
#if BUILDFLAG(IS_OZONE)
    if (ui::OzonePlatform::RunningOnWaylandForTest()) {
      GTEST_SKIP() << "Incremental dragging times out on Wayland Mutter";
    }
#endif

    TabStripModel* tab_strip_model = browser()->GetTabStripModel();
    ASSERT_NE(nullptr, tab_strip_model);
    const int leading_step = LeadingStep();
    const int trailing_step = TrailingStep();
    std::optional<tab_groups::TabGroupId> group0_id;
    std::optional<tab_groups::TabGroupId> group1_id;
    tabs::TabInterface* tab0 = nullptr;
    tabs::TabInterface* tab1 = nullptr;
    tabs::TabInterface* tab2 = nullptr;
    tabs::TabInterface* tab3 = nullptr;
    tabs::TabInterface* tab4 = nullptr;
    tabs::TabInterface* tab5 = nullptr;

    RunTestSequence(
        Do([&]() {
          AddTabsUntilScrolling();
          group0_id = tab_strip_model->AddToNewGroup({0, 1, 2, 3});
          group1_id = tab_strip_model->AddToNewGroup({4, 5});
          RemoveTabsUntilNotScrolling();
          tab0 = tab_strip_model->GetTabAtIndex(0);
          tab1 = tab_strip_model->GetTabAtIndex(1);
          tab2 = tab_strip_model->GetTabAtIndex(2);
          tab3 = tab_strip_model->GetTabAtIndex(3);
          tab4 = tab_strip_model->GetTabAtIndex(4);
          tab5 = tab_strip_model->GetTabAtIndex(5);
        }),
        // Drag tabs 0, 1, 2 (using the middle tab 1) out of Group 0 into the
        // unpinned space between Group 0 and Group 1, then into Group 1.
        SelectTabsInRange(0, 2), StartDragAtTab(1),
        DragToContainerIncrementally(
            base::BindLambdaForTesting([this]() -> DraggedTabsContainer* {
              return GetUnpinnedContainer();
            }),
            /*step=*/trailing_step),
        Do([&]() {
          EXPECT_EQ(0, tab_strip_model->GetIndexOfTab(tab3));
          EXPECT_EQ(1, tab_strip_model->GetIndexOfTab(tab0));
          EXPECT_EQ(2, tab_strip_model->GetIndexOfTab(tab1));
          EXPECT_EQ(3, tab_strip_model->GetIndexOfTab(tab2));
          EXPECT_EQ(4, tab_strip_model->GetIndexOfTab(tab4));
          EXPECT_EQ(5, tab_strip_model->GetIndexOfTab(tab5));
          EXPECT_EQ(group0_id, tab3->GetGroup());
          EXPECT_EQ(std::nullopt, tab0->GetGroup());
          EXPECT_EQ(std::nullopt, tab1->GetGroup());
          EXPECT_EQ(std::nullopt, tab2->GetGroup());
          EXPECT_EQ(group1_id, tab4->GetGroup());
          EXPECT_EQ(group1_id, tab5->GetGroup());
        }),
        DragToContainerIncrementally(
            base::BindLambdaForTesting([this]() -> DraggedTabsContainer* {
              return GetTabGroupViewAt(1);
            }),
            /*step=*/trailing_step),
        Do([&]() {
          EXPECT_EQ(group0_id, tab3->GetGroup());
          EXPECT_EQ(group1_id, tab0->GetGroup());
          EXPECT_EQ(group1_id, tab1->GetGroup());
          EXPECT_EQ(group1_id, tab2->GetGroup());
          EXPECT_EQ(group1_id, tab4->GetGroup());
          EXPECT_EQ(group1_id, tab5->GetGroup());
        }),
        // Drag tabs 0, 1, 2 back out of Group 1 into the unpinned space between
        // the two groups, and then back into Group 0.
        DragToContainerIncrementally(
            base::BindLambdaForTesting([this]() -> DraggedTabsContainer* {
              return GetUnpinnedContainer();
            }),
            /*step=*/leading_step),
        Do([&]() {
          EXPECT_EQ(0, tab_strip_model->GetIndexOfTab(tab3));
          EXPECT_EQ(1, tab_strip_model->GetIndexOfTab(tab0));
          EXPECT_EQ(2, tab_strip_model->GetIndexOfTab(tab1));
          EXPECT_EQ(3, tab_strip_model->GetIndexOfTab(tab2));
          EXPECT_EQ(4, tab_strip_model->GetIndexOfTab(tab4));
          EXPECT_EQ(5, tab_strip_model->GetIndexOfTab(tab5));
          EXPECT_EQ(group0_id, tab3->GetGroup());
          EXPECT_EQ(std::nullopt, tab0->GetGroup());
          EXPECT_EQ(std::nullopt, tab1->GetGroup());
          EXPECT_EQ(std::nullopt, tab2->GetGroup());
          EXPECT_EQ(group1_id, tab4->GetGroup());
          EXPECT_EQ(group1_id, tab5->GetGroup());
        }),
        DragToContainerIncrementally(
            base::BindLambdaForTesting([this]() -> DraggedTabsContainer* {
              return GetTabGroupViewAt(0);
            }),
            /*step=*/leading_step),
        Do([&]() {
          EXPECT_EQ(0, tab_strip_model->GetIndexOfTab(tab3));
          EXPECT_EQ(1, tab_strip_model->GetIndexOfTab(tab0));
          EXPECT_EQ(2, tab_strip_model->GetIndexOfTab(tab1));
          EXPECT_EQ(3, tab_strip_model->GetIndexOfTab(tab2));
          EXPECT_EQ(4, tab_strip_model->GetIndexOfTab(tab4));
          EXPECT_EQ(5, tab_strip_model->GetIndexOfTab(tab5));
          EXPECT_EQ(group0_id, tab3->GetGroup());
          EXPECT_EQ(group0_id, tab0->GetGroup());
          EXPECT_EQ(group0_id, tab1->GetGroup());
          EXPECT_EQ(group0_id, tab2->GetGroup());
          EXPECT_EQ(group1_id, tab4->GetGroup());
          EXPECT_EQ(group1_id, tab5->GetGroup());
        }),
        ReleaseMouse(), PollState(kDragStatePoller, GetDragActive()),
        WaitForState(kDragStatePoller, false));
  }
};

IN_PROC_BROWSER_TEST_P(HorizontalTabDragTest, DragMultipleCompressedTabs) {
  int strip_collective_width = 0;

  RunTestSequence(
      // Add tabs until they are compressed.
      Do([this]() {
        for (int i = 0; i < 11; ++i) {
          chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                           /*foreground=*/false);
        }
        views::test::RunScheduledLayout(&GetBrowserView());
      }),
      // Select multiple contiguous tabs.
      Do([this]() {
        ui::ListSelectionModel selection;
        selection.SetSelectedIndex(2);
        selection.AddIndexToSelection(1);
        selection.AddIndexToSelection(2);
        selection.AddIndexToSelection(3);
        browser()->GetTabStripModel()->SetSelectionFromModel(selection);
        views::test::RunScheduledLayout(&GetBrowserView());
      }),
      // Record the collective width of the selected tabs in the tab strip.
      Do([&]() {
        views::View* tab1 = GetTabViewAt(1);
        views::View* tab3 = GetTabViewAt(3);
        ASSERT_TRUE(tab1 && tab3);
        strip_collective_width =
            std::max(tab1->bounds().right(), tab3->bounds().right()) -
            std::min(tab1->bounds().x(), tab3->bounds().x());
      }),
      StartDragBetweenTabs(2, 0), PollState(kDragStatePoller, GetDragActive()),
      WaitForState(kDragStatePoller, true),
      // Verify the collective width in the drag view matches the tab strip.
      Do([&]() {
        auto* unpinned_container = GetUnpinnedContainer();
        ASSERT_TRUE(unpinned_container);
        ASSERT_TRUE(unpinned_container->IsHandlingDrag());
        EXPECT_EQ(unpinned_container->GetDraggingViewsBounds().width(),
                  strip_collective_width);
      }),
      ReleaseMouse(), WaitForState(kDragStatePoller, false));
}

IN_PROC_BROWSER_TEST_P(HorizontalTabDragTest,
                       MultiTabDragReversesQuicklyAfterSwap) {
#if BUILDFLAG(IS_OZONE)
  if (ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Incremental dragging times out on Wayland Mutter";
  }
#endif
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  const int leading_step = LeadingStep();
  const int trailing_step = TrailingStep();
  tabs::TabInterface* tab8 = nullptr;

  RunTestSequence(
      Do([this, tab_strip_model, &tab8]() {
        // Add 9 tabs so selecting 8 contiguous tabs still leaves trailing tabs.
        for (int i = 0; i < 9; ++i) {
          chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                           /*foreground=*/false);
        }
        views::test::RunScheduledLayout(&GetBrowserView());
        tab8 = tab_strip_model->GetTabAtIndex(8);
      }),
      // Select tabs 0 through 7 and start dragging from tab 3.
      SelectTabsInRange(0, 7), StartDragAtTab(3),
      // Drag toward the trailing edge until the selected tabs swap past tab 8.
      Do([this, tab_strip_model, &tab8, trailing_step]() {
        const gfx::Rect draggable_bounds =
            GetTabStripRegionView()->GetTabStripDraggableBounds();
        while (tab_strip_model->GetIndexOfTab(tab8) != 0) {
          StepDrag(trailing_step * 4);
          if (HasFatalFailure()) {
            return;
          }
          ASSERT_TRUE(draggable_bounds.Contains(current_mouse_pos_))
              << "Reached edge of draggable bounds without swapping past tab8";
        }
        // Verify the collective width would yield a threshold larger than
        // 20 DIP if scaled by all dragged tabs.
        const int collective_width =
            GetUnpinnedContainer()->GetDraggingViewsBounds().width();
        const int n_scaled_threshold = base::ClampRound(
            static_cast<double>(collective_width) /
            TabStyle::Get()->GetStandardWidth(/*is_split=*/false) * 16);
        ASSERT_GT(n_scaled_threshold, 20);
      }),
      // Drag back 20 DIP toward the leading edge. Since the threshold is scaled
      // by a single tab (at most 16 DIP), the tabs should immediately swap
      // back.
      Do([this, leading_step]() { StepDrag(leading_step * 20); }),
      Do([tab_strip_model, &tab8]() {
        EXPECT_EQ(8, tab_strip_model->GetIndexOfTab(tab8));
      }),
      ReleaseMouseAsync(), PollState(kDragStatePoller, GetDragActive()),
      WaitForState(kDragStatePoller, false));
}

IN_PROC_BROWSER_TEST_P(HorizontalTabDragTest,
                       DetachCompressedTabPreservesBoundsDuringDrag) {
  gfx::Rect initial_tab_bounds;

  RunTestSequence(
      Do([this]() {
        for (int i = 0; i < 11; ++i) {
          chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                           /*foreground=*/false);
        }
        views::test::RunScheduledLayout(&GetBrowserView());
      }),
      Do([&]() {
        views::View* tab5 = GetTabViewAt(5);
        ASSERT_TRUE(tab5);
        initial_tab_bounds = tab5->bounds();
        EXPECT_GT(initial_tab_bounds.x(), 0);
      }),
      PollState(kBrowserCountPoller, GetBrowserCount()),
      PollState(kDragStatePoller, GetDragActive()),
      StartDragTabByOffset(5, gfx::Vector2d(is_rtl() ? -15 : 15, 0)),
      WaitForState(kDragStatePoller, true), MoveMouseOutOfTabstrip(),
      WaitForState(kBrowserCountPoller, 2u), WaitForDetachedWindowVisible(),
      Do([&]() {
        views::View* detached_tab = GetDetachedTabView();
        ASSERT_TRUE(detached_tab);

        // Preserves compressed tab width while dragging in the detached window.
        // Matches legacy
        // DetachToBrowserTabDragControllerTest.DetachToOwnWindow.
        EXPECT_EQ(detached_tab->bounds().width(), initial_tab_bounds.width());

        // Preserves the horizontal drag offset (+15px leading offset from drag
        // start). Matches legacy
        // TabStripTest.RelayoutAfterDraggedTabBoundsUpdate.
        EXPECT_EQ(detached_tab->bounds().x(), initial_tab_bounds.x() + 15);

        // The cursor remains anchored directly over the tab.
        bool check_screen_bounds =
            detached_tab->GetWidget()->IsMoveLoopSupported();
#if BUILDFLAG(IS_OZONE)
        check_screen_bounds &= !ui::OzonePlatform::RunningOnWaylandForTest() &&
                               !ui::OzonePlatform::RunningOnX11ForTest();
#endif
        if (check_screen_bounds) {
          EXPECT_TRUE(detached_tab->GetBoundsInScreen().Contains(
              display::Screen::Get()->GetCursorScreenPoint()));
        }
      }),
      ReleaseAndVerifyDetachedTabExpands(initial_tab_bounds));
}

IN_PROC_BROWSER_TEST_P(HorizontalTabDragTest,
                       DetachTabPastTrailingEdgeStartsAtZero) {
#if BUILDFLAG(IS_OZONE)
  // Wayland clients do not receive global coordinates outside surfaces and
  // exit via a synthesized vertical detach on wl_data_device.leave even when
  // window move loops (xdg_toplevel_drag_v1) are supported.
  if (ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Wayland cannot track horizontal offsets past window edge";
  }
#endif
  // System DnD cannot track horizontal offsets past the trailing edge of the
  // window, exiting via a synthesized vertical detach instead. This is
  // consistent with the legacy horizontal tab strip behavior.
  if (!GetBrowserView().GetWidget()->IsMoveLoopSupported()) {
    GTEST_SKIP() << "Not relevant for fallback tab dragging";
  }

  gfx::Rect initial_tab_bounds;

  RunTestSequence(
      Do([this]() {
        for (int i = 0; i < 11; ++i) {
          chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                           /*foreground=*/false);
        }
        views::test::RunScheduledLayout(&GetBrowserView());
      }),
      Do([&]() {
        views::View* tab0 = GetTabViewAt(0);
        ASSERT_TRUE(tab0);
        initial_tab_bounds = tab0->bounds();
      }),
      PollState(kBrowserCountPoller, GetBrowserCount()),
      PollState(kDragStatePoller, GetDragActive()),
      // Move 15px toward the trailing edge to cross the drag threshold and
      // start dragging.
      StartDragTabByOffset(0, gfx::Vector2d(is_rtl() ? -15 : 15, 0)),
      WaitForState(kDragStatePoller, true),
      // Drag past the trailing edge of the browser view to detach
      // horizontally.
      MoveMouseTo(base::BindLambdaForTesting([this]() {
        const gfx::Rect window_bounds = GetBrowserView().GetBoundsInScreen();
        return gfx::Point(
            is_rtl() ? window_bounds.x() - 50 : window_bounds.right() + 50,
            window_bounds.y() + 20);
      })),
      WaitForState(kBrowserCountPoller, 2u), WaitForDetachedWindowVisible(),
      Do([&]() {
        views::View* detached_tab = GetDetachedTabView();
        ASSERT_TRUE(detached_tab);

        // Tabs detached horizontally start at the beginning of the tab strip.
        // Matches legacy TabDragController::GetTabOffsetForDetachedWindow.
        EXPECT_EQ(detached_tab->bounds().x(), 0);
        EXPECT_EQ(detached_tab->bounds().width(), initial_tab_bounds.width());
        bool check_screen_bounds =
            detached_tab->GetWidget()->IsMoveLoopSupported();
#if BUILDFLAG(IS_OZONE)
        check_screen_bounds &= !ui::OzonePlatform::RunningOnWaylandForTest() &&
                               !ui::OzonePlatform::RunningOnX11ForTest();
#endif
        if (check_screen_bounds) {
          EXPECT_TRUE(detached_tab->GetBoundsInScreen().Contains(
              display::Screen::Get()->GetCursorScreenPoint()));
        }
      }),
      ReleaseAndVerifyDetachedTabExpands(initial_tab_bounds));
}

IN_PROC_BROWSER_TEST_P(HorizontalTabDragTest,
                       GestureScrollEndWithoutDragDoesNotSynthesizeTapOnTab) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);

  chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                   /*foreground=*/false);
  views::test::RunScheduledLayout(&GetBrowserView());

  // Select both Tab 0 and Tab 1 (with Tab 0 active).
  ui::ListSelectionModel selection;
  selection.SetSelectedIndex(0);
  selection.AddIndexToSelection(0);
  selection.AddIndexToSelection(1);
  tab_strip_model->SetSelectionFromModel(selection);
  views::test::RunScheduledLayout(&GetBrowserView());
  ASSERT_TRUE(tab_strip_model->IsTabSelected(0));
  ASSERT_TRUE(tab_strip_model->IsTabSelected(1));
  ASSERT_EQ(0, tab_strip_model->active_index());

  views::View* tab1_view = GetTabViewAt(1);
  ASSERT_NE(nullptr, tab1_view);

  // Start a gesture scroll on Tab 1 that stays under kMinimumDragDistance and
  // ends without starting a drag. Because Tab 1 is already part of a
  // multi-selection, kGestureTapDown and kGestureScrollBegin preserve the
  // multi-selection, and kGestureScrollEnd / kGestureEnd must not synthesize a
  // redundant kGestureTap that calls SelectTab and collapses the selection.
  DispatchGestureToView(
      tab1_view, ui::GestureEventDetails(ui::EventType::kGestureTapDown));
  DispatchGestureToView(
      tab1_view,
      ui::GestureEventDetails(ui::EventType::kGestureScrollBegin, 3.0f, 0.0f));
  EXPECT_TRUE(TabDragController::IsActive());

  DispatchGestureToView(
      tab1_view, ui::GestureEventDetails(ui::EventType::kGestureScrollEnd));
  DispatchGestureToView(tab1_view,
                        ui::GestureEventDetails(ui::EventType::kGestureEnd));
  EXPECT_FALSE(TabDragController::IsActive());

  EXPECT_TRUE(tab_strip_model->IsTabSelected(0));
  EXPECT_TRUE(tab_strip_model->IsTabSelected(1));
  EXPECT_EQ(0, tab_strip_model->active_index());
}

IN_PROC_BROWSER_TEST_P(HorizontalTabDragTest,
                       GestureEndWithoutDragDoesNotToggleTabGroupHeader) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);

  chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                   /*foreground=*/false);
  tab_groups::TabGroupId group_id = tab_strip_model->AddToNewGroup({1});
  views::test::RunScheduledLayout(&GetBrowserView());
  ASSERT_FALSE(tab_strip_model->IsGroupCollapsed(group_id));

  views::View* group_header =
      GetBrowserView().tab_strip_view()->GetTabGroupAnchorView(group_id);
  ASSERT_NE(nullptr, group_header);

  // A long press that ends without dragging (or where kGestureLongTap is
  // canceled by tiny movement under kMinimumDragDistance) must not synthesize a
  // kGestureTap that toggles the group header's collapsed state.
  DispatchGestureToView(
      group_header, ui::GestureEventDetails(ui::EventType::kGestureTapDown));
  DispatchGestureToView(
      group_header, ui::GestureEventDetails(ui::EventType::kGestureLongPress));
  EXPECT_TRUE(TabDragController::IsActive());
  DispatchGestureToView(group_header,
                        ui::GestureEventDetails(ui::EventType::kGestureEnd));
  EXPECT_FALSE(TabDragController::IsActive());
  EXPECT_FALSE(tab_strip_model->IsGroupCollapsed(group_id));

  // A short scroll/fling that stays under kMinimumDragDistance must also not
  // synthesize a kGestureTap that toggles the group header's collapsed state.
  const bool collapsed_before_fling =
      tab_strip_model->IsGroupCollapsed(group_id);
  DispatchGestureToView(
      group_header, ui::GestureEventDetails(ui::EventType::kGestureTapDown));
  DispatchGestureToView(
      group_header,
      ui::GestureEventDetails(ui::EventType::kGestureScrollBegin, 3.0f, 0.0f));
  EXPECT_TRUE(TabDragController::IsActive());
  DispatchGestureToView(
      group_header,
      ui::GestureEventDetails(ui::EventType::kScrollFlingStart, 100.0f, 0.0f));
  DispatchGestureToView(group_header,
                        ui::GestureEventDetails(ui::EventType::kGestureEnd));
  EXPECT_FALSE(TabDragController::IsActive());
  EXPECT_EQ(collapsed_before_fling,
            tab_strip_model->IsGroupCollapsed(group_id));
}

IN_PROC_BROWSER_TEST_P(HorizontalTabDragTest, DragPinnedTab) {
  RunTestSequence(Do([this]() {
                    chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                                     /*foreground=*/false);
                    chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                                     /*foreground=*/false);
                    browser()->GetTabStripModel()->SetTabPinned(0, true);
                    browser()->GetTabStripModel()->SetTabPinned(1, true);
                    views::test::RunScheduledLayout(&GetBrowserView());
                  }),
                  StartDragTabByOffset(0,
                                       gfx::Vector2d(is_rtl() ? -15 : 15, 0)),
                  PollState(kDragStatePoller, GetDragActive()),
                  WaitForState(kDragStatePoller, true), Do([this]() {
                    auto* region = views::AsViewClass<BaseTabStripRegionView>(
                        GetBrowserView().tab_strip_view());
                    views::View* pinned_container =
                        region ? region->GetPinnedTabsContainer() : nullptr;
                    ASSERT_TRUE(pinned_container);
                    views::View* tab0 = GetTabViewAt(0);
                    views::View* tab1 = GetTabViewAt(1);
                    ASSERT_TRUE(tab0 && tab1);
                    EXPECT_TRUE(tab0->GetVisible());
                    EXPECT_TRUE(tab1->GetVisible());
                    EXPECT_TRUE(pinned_container->GetBoundsInScreen().Contains(
                        tab0->GetBoundsInScreen()));
                    EXPECT_TRUE(pinned_container->GetBoundsInScreen().Contains(
                        tab1->GetBoundsInScreen()));
                  }),
                  ReleaseMouse(), WaitForState(kDragStatePoller, false));
}

IN_PROC_BROWSER_TEST_P(HorizontalTabDragTest,
                       DragMultipleCompressedTabsOutOfAndIntoGroup) {
  TestDragMultipleCompressedTabsOutOfAndIntoGroup();
}

IN_PROC_BROWSER_TEST_P(HorizontalTabDragTest,
                       DragMultipleCompressedTabsBetweenTwoGroups) {
  TestDragMultipleCompressedTabsBetweenTwoGroups();
}

IN_PROC_BROWSER_TEST_P(HorizontalTabDragTest, DragTabReorders) {
  tabs::TabInterface* original_tab_0 = nullptr;
  tabs::TabInterface* original_tab_1 = nullptr;
  tabs::TabInterface* original_tab_2 = nullptr;

  RunTestSequence(
      Do([this, &original_tab_0, &original_tab_1, &original_tab_2]() {
        chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                         /*foreground=*/false);
        chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                         /*foreground=*/false);
        views::test::RunScheduledLayout(&GetBrowserView());
        original_tab_0 = browser()->GetTabStripModel()->GetTabAtIndex(0);
        original_tab_1 = browser()->GetTabStripModel()->GetTabAtIndex(1);
        original_tab_2 = browser()->GetTabStripModel()->GetTabAtIndex(2);
      }),
      StartDragBetweenTabs(0, 1), PollState(kDragStatePoller, GetDragActive()),
      WaitForState(kDragStatePoller, true), Do([this, &original_tab_0]() {
        // While dragging Tab 0 over Tab 1, the model should reorder and show
        // Tab 0 moved to index 1.
        EXPECT_EQ(browser()->GetTabStripModel()->GetIndexOfTab(original_tab_0),
                  1);
      }),
      ReleaseMouse(), WaitForState(kDragStatePoller, false),
      StopObservingState(kDragStatePoller),
      Do([this, &original_tab_0, &original_tab_1, &original_tab_2]() {
        EXPECT_EQ(browser()->GetTabStripModel()->GetIndexOfTab(original_tab_0),
                  1);
        EXPECT_EQ(browser()->GetTabStripModel()->GetIndexOfTab(original_tab_1),
                  0);
        EXPECT_EQ(browser()->GetTabStripModel()->GetIndexOfTab(original_tab_2),
                  2);
      }),
      StartDragBetweenTabs(2, 1), PollState(kDragStatePoller, GetDragActive()),
      WaitForState(kDragStatePoller, true), Do([this, &original_tab_2]() {
        EXPECT_EQ(browser()->GetTabStripModel()->GetIndexOfTab(original_tab_2),
                  1);
      }),
      ReleaseMouse(), WaitForState(kDragStatePoller, false),
      Do([this, &original_tab_0, &original_tab_1, &original_tab_2]() {
        EXPECT_EQ(browser()->GetTabStripModel()->GetIndexOfTab(original_tab_1),
                  0);
        EXPECT_EQ(browser()->GetTabStripModel()->GetIndexOfTab(original_tab_2),
                  1);
        EXPECT_EQ(browser()->GetTabStripModel()->GetIndexOfTab(original_tab_0),
                  2);
      }));
}

// TODO(crbug.com/589969023): Flaky on Linux. Re-enable once deflaked.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_DetachPinnedTabPreservesBoundsDuringDrag \
  DISABLED_DetachPinnedTabPreservesBoundsDuringDrag
#else
#define MAYBE_DetachPinnedTabPreservesBoundsDuringDrag \
  DetachPinnedTabPreservesBoundsDuringDrag
#endif
IN_PROC_BROWSER_TEST_P(HorizontalTabDragTest,
                       MAYBE_DetachPinnedTabPreservesBoundsDuringDrag) {
  gfx::Rect initial_tab_bounds;

  RunTestSequence(
      Do([this]() {
        chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                         /*foreground=*/false);
        chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                         /*foreground=*/false);
        browser()->GetTabStripModel()->SetTabPinned(0, true);
        browser()->GetTabStripModel()->SetTabPinned(1, true);
        views::test::RunScheduledLayout(&GetBrowserView());
      }),
      Do([&]() {
        views::View* tab1 = GetTabViewAt(1);
        ASSERT_TRUE(tab1);
        initial_tab_bounds = tab1->bounds();
        EXPECT_GT(initial_tab_bounds.x(), 0);
      }),
      PollState(kBrowserCountPoller, GetBrowserCount()),
      PollState(kDragStatePoller, GetDragActive()),
      StartDragTabByOffset(1, gfx::Vector2d(0, 100)),
      WaitForState(kBrowserCountPoller, 2u), WaitForDetachedWindowVisible(),
      Do([&]() {
        views::View* detached_tab = GetDetachedTabView();
        ASSERT_TRUE(detached_tab);

        // Preserves the pinned tab's relative X offset during drag.
        EXPECT_EQ(detached_tab->bounds().x(), initial_tab_bounds.x());
        EXPECT_EQ(detached_tab->bounds().width(), initial_tab_bounds.width());

        // The cursor remains anchored directly over the pinned tab.
        bool check_screen_bounds =
            detached_tab->GetWidget()->IsMoveLoopSupported();
#if BUILDFLAG(IS_OZONE)
        check_screen_bounds &= !ui::OzonePlatform::RunningOnWaylandForTest() &&
                               !ui::OzonePlatform::RunningOnX11ForTest();
#endif
        if (check_screen_bounds) {
          EXPECT_TRUE(detached_tab->GetBoundsInScreen().Contains(
              display::Screen::Get()->GetCursorScreenPoint()));
        }
      }),
      ReleaseMouseAsync(), WaitForState(kDragStatePoller, false));
}

IN_PROC_BROWSER_TEST_P(HorizontalTabDragTest, VerticalDetachMagnetism) {
  tabs::TabInterface* original_tab_0 = nullptr;
  int target_x = 0;
  auto move_below_strip = [this, &target_x](int vertical_offset) {
    return MoveMouseTo(base::BindLambdaForTesting([this, &target_x,
                                                   vertical_offset]() {
      const gfx::Rect draggable_bounds =
          GetTabStripRegionView()->GetTabStripDraggableBounds();
      return gfx::Point(target_x, draggable_bounds.bottom() + vertical_offset);
    }));
  };

  RunTestSequence(
      Do([this, &original_tab_0, &target_x]() {
        chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                         /*foreground=*/false);
        chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                         /*foreground=*/false);
        views::test::RunScheduledLayout(&GetBrowserView());
        original_tab_0 = browser()->GetTabStripModel()->GetTabAtIndex(0);
        target_x = GetTabViewAt(1)->GetBoundsInScreen().CenterPoint().x();
      }),
      PollState(kBrowserCountPoller, GetBrowserCount()),
      PollState(kDragStatePoller, GetDragActive()),
      StartDragTabByOffset(0, gfx::Vector2d(TrailingStep() * 15, 0)),
      WaitForState(kDragStatePoller, true),
      // Dragging within the vertical detach magnetism keeps the tab attached
      // and reorders it within the tab strip.
      move_below_strip(TabDragController::kVerticalDetachMagnetism - 1),
      RunScheduledLayout(), Do([this, &original_tab_0]() {
        EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
        EXPECT_TRUE(TabDragController::IsActive());
        EXPECT_EQ(1,
                  browser()->GetTabStripModel()->GetIndexOfTab(original_tab_0));
      }),
      // Dragging past the vertical detach magnetism detaches into a new window.
      move_below_strip(TabDragController::kVerticalDetachMagnetism),
      WaitForState(kBrowserCountPoller, 2u), WaitForDetachedWindowVisible(),
      ReleaseMouseAsync(), WaitForState(kDragStatePoller, false));
}

class TabbedWebAppTabDragTest : public HorizontalTabDragTest {
 public:
  const std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures()
      override {
    auto enabled = HorizontalTabDragTest::GetEnabledFeatures();
    enabled.push_back({blink::features::kDesktopPWAsTabStrip, {}});
    return enabled;
  }

  webapps::AppId InstallMockAppWithHomeTab() {
    auto web_app_info =
        web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(
            GURL("https://www.example.com"));
    web_app_info->title = u"A tabbed web app";
    web_app_info->user_display_mode =
        web_app::mojom::UserDisplayMode::kStandalone;
    web_app_info->display_override = {
        web_app::DisplayOverride::Create(blink::mojom::DisplayMode::kTabbed)};
    blink::Manifest::TabStrip manifest_tab_strip;
    manifest_tab_strip.home_tab = blink::Manifest::HomeTabParams();
    web_app_info->tab_strip = std::move(manifest_tab_strip);

    return web_app::test::InstallWebApp(browser()->GetProfile(),
                                        std::move(web_app_info));
  }

  void SetUpTabbedWebAppWithHomeAndSecondTab() {
    webapps::AppId app_id = InstallMockAppWithHomeTab();
    BrowserWindowInterface* const app_browser =
        web_app::LaunchWebAppBrowserAndWait(browser()->GetProfile(), app_id);
    ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

    CloseBrowserSynchronously(browser());
    ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
    SetBrowser(app_browser);
    ASSERT_EQ(app_browser, browser());

    chrome::AddTabAt(browser(), GURL("https://www.example.com/newpage"), -1,
                     /*foreground=*/false);
    views::test::RunScheduledLayout(&GetBrowserView());
    ASSERT_EQ(2, browser()->GetTabStripModel()->count());
    ASSERT_TRUE(browser()->GetTabStripModel()->IsTabPinned(0));
  }

 private:
  web_app::OsIntegrationTestOverrideBlockingRegistration faked_os_integration_;
};

IN_PROC_BROWSER_TEST_P(TabbedWebAppTabDragTest, IsHomeTabNotDetachable) {
  ASSERT_NO_FATAL_FAILURE(SetUpTabbedWebAppWithHomeAndSecondTab());

  TabDragContext* drag_context = GetTabStripRegionView()->GetDragContext();
  ASSERT_TRUE(drag_context);
  EXPECT_FALSE(drag_context->IsTabDetachable(GetTabViewAt(0)));
  EXPECT_TRUE(drag_context->IsTabDetachable(GetTabViewAt(1)));
  views::View non_tab_view;
  EXPECT_TRUE(drag_context->IsTabDetachable(&non_tab_view));
}

IN_PROC_BROWSER_TEST_P(HorizontalTabDragTest,
                       GroupHeaderDragShowsHighlightAndHidesLine) {
  RunTestSequence(
      AddInstrumentedTab(kSecondTab, GURL(chrome::kChromeUIBookmarksURL), 1),
      AddInstrumentedTab(kThirdTab, GURL(chrome::kChromeUISettingsURL), 2),
      AddTabsToNewGroup({1, 2}), Do([this]() {
        TabGroupView* const group_view = GetTabGroupViewAt(0);
        ASSERT_NE(group_view, nullptr);
        EXPECT_TRUE(group_view->group_line()->GetVisible());
        EXPECT_FALSE(group_view->group_highlight()->GetVisible());
      }),
      StartDragFromGroupToTab(0, 0),
      PollState(kDragStatePoller, GetDragActive()),
      WaitForState(kDragStatePoller, true), RunScheduledLayout(), Do([this]() {
        TabGroupView* const group_view = GetTabGroupViewAt(0);
        ASSERT_NE(group_view, nullptr);
        const int leading_padding =
            TabGroupStyle::GetLeadingGroupHeaderPadding();
        const int trailing_padding =
            TabGroupStyle::GetTrailingGroupHeaderPadding();
        const int expected_width = group_view->group_header()->width() +
                                   leading_padding + trailing_padding;
        EXPECT_FALSE(group_view->group_line()->GetVisible());
        EXPECT_TRUE(group_view->group_highlight()->GetVisible());
        EXPECT_EQ(group_view->group_highlight()->bounds(),
                  gfx::Rect(-leading_padding, 0, expected_width,
                            group_view->height()));
        EXPECT_EQ(GetUnpinnedContainer()->GetDraggingViewsBounds().width(),
                  expected_width);
      }),
      ReleaseMouse(), WaitForState(kDragStatePoller, false),
      RunScheduledLayout(), Do([this]() {
        TabGroupView* const group_view = GetTabGroupViewAt(0);
        ASSERT_NE(group_view, nullptr);
        EXPECT_TRUE(group_view->group_line()->GetVisible());
        EXPECT_FALSE(group_view->group_highlight()->GetVisible());
      }));
}

// Detachable tabs are not supported for PWAs on Mac.
// TODO(crbug.com/40245163): Enable this test for Linux (uses
// ReleaseMouseAsync(); see crbug.com/582409410 / crrev.com/c/7915696).
#if !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_LINUX)
IN_PROC_BROWSER_TEST_P(TabbedWebAppTabDragTest, CantDragHomeTab) {
  ASSERT_NO_FATAL_FAILURE(SetUpTabbedWebAppWithHomeAndSecondTab());

  tabs::TabInterface* const home_tab =
      browser()->GetTabStripModel()->GetTabAtIndex(0);

  RunTestSequenceInContext(
      BrowserElements::From(browser())->GetContext(),
      WaitForShow(kTabStripRegionElementId),
      PollState(kDragStatePoller, GetDragActive()),
      StartDragTabByOffset(0, gfx::Vector2d(0, 100)),
      WaitForState(kDragStatePoller, true), ReleaseMouseAsync(),
      WaitForState(kDragStatePoller, false), Do([&]() {
        EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
        EXPECT_EQ(2, browser()->GetTabStripModel()->count());
        EXPECT_TRUE(browser()->GetTabStripModel()->IsTabPinned(0));
        EXPECT_EQ(home_tab, browser()->GetTabStripModel()->GetTabAtIndex(0));
      }));
}
#endif  // !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_LINUX)

namespace {

std::string TabDragTestParamName(
    const testing::TestParamInfo<std::tuple<TabStripOrientation, bool>>& info) {
  const std::string orientation =
      std::get<0>(info.param) == TabStripOrientation::kVertical ? "Vertical"
                                                                : "Horizontal";
  const std::string direction = std::get<1>(info.param) ? "RTL" : "LTR";
  return orientation + "_" + direction;
}

std::string DirectionParamName(const testing::TestParamInfo<bool>& info) {
  return info.param ? "RTL" : "LTR";
}

}  // namespace

INSTANTIATE_TEST_SUITE_P(
    All,
    TabDragTest,
    testing::Combine(testing::Values(TabStripOrientation::kVertical,
                                     TabStripOrientation::kHorizontal),
                     testing::Bool()),
    TabDragTestParamName);

INSTANTIATE_TEST_SUITE_P(
    All,
    TabDragFocusModeTest,
    testing::Combine(testing::Values(TabStripOrientation::kVertical,
                                     TabStripOrientation::kHorizontal),
                     testing::Bool()),
    TabDragTestParamName);

INSTANTIATE_TEST_SUITE_P(All,
                         VerticalTabDragTest,
                         testing::Bool(),
                         DirectionParamName);

INSTANTIATE_TEST_SUITE_P(All,
                         HorizontalTabDragTest,
                         testing::Bool(),
                         DirectionParamName);

INSTANTIATE_TEST_SUITE_P(All,
                         TabbedWebAppTabDragTest,
                         testing::Bool(),
                         DirectionParamName);

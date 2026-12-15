// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/vertical_tab_iph_controller.h"

#include <string>

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/common/pref_names.h"
#include "components/browser_apis/tab_strip/types/node_id.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/prefs/pref_service.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view.h"

namespace {
// Delay before showing the IPH to avoid interrupting the user's immediate flow.
constexpr base::TimeDelta kPromoDelay = base::Seconds(3);

// The ratio of current tab width to standard width below which we suggest
// vertical tabs.
constexpr float kTabShrinkageThreshold = 0.5f;

}  // namespace

DEFINE_USER_DATA(VerticalTabIphController);

VerticalTabIphController::VerticalTabIphController(
    BrowserWindowInterface* interface)
    : browser_window_interface_(interface),
      scoped_data_(interface->GetUnownedUserDataHost(), *this) {
  auto* tab_strip_model = browser_window_interface_->GetTabStripModel();
  auto* profile_prefs =
      Profile::FromBrowserContext(tab_strip_model->profile())->GetPrefs();
  if (!profile_prefs->GetBoolean(prefs::kVerticalTabsEnabledFirstTime) &&
      !profile_prefs->GetBoolean(prefs::kVerticalTabsEnabled)) {
    tab_strip_model->AddObserver(this);
  }
}

VerticalTabIphController::~VerticalTabIphController() = default;

// static
VerticalTabIphController* VerticalTabIphController::From(
    BrowserWindowInterface* interface) {
  return interface ? Get(interface->GetUnownedUserDataHost()) : nullptr;
}

void VerticalTabIphController::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  // We check the criteria whenever a tab is added or the selection changes
  if (change.type() == TabStripModelChange::kInserted) {
    promo_timer_.Start(FROM_HERE, kPromoDelay, this,
                       &VerticalTabIphController::MaybeShowPromo);
  }
}

void VerticalTabIphController::MaybeShowPromo() {
  auto* tab_strip_model = browser_window_interface_->GetTabStripModel();
  auto* profile_prefs =
      Profile::FromBrowserContext(tab_strip_model->profile())->GetPrefs();
  if (profile_prefs->GetBoolean(prefs::kVerticalTabsEnabled) ||
      profile_prefs->GetBoolean(prefs::kVerticalTabsEnabledFirstTime)) {
    tab_strip_model->RemoveObserver(this);
    return;
  }

  if (tab_strip_model->count() <=
      feature_engagement::kIPHVerticalTabstripTutorialMinTabsParam.Get()) {
    return;
  }

  const int first_unpinned_index = tab_strip_model->IndexOfFirstNonPinnedTab();
  if (first_unpinned_index >= tab_strip_model->count()) {
    return;
  }

  // If the unpinned tab is shrunk significantly compared to its standard
  // width show the IPH.
  tabs::TabInterface* first_unpinned_tab =
      tab_strip_model->GetTabAtIndex(first_unpinned_index);
  if (!first_unpinned_tab) {
    return;
  }

  bool is_tab_shrunk = false;
  if (BrowserView* const browser_view =
          BrowserView::GetBrowserViewForBrowser(browser_window_interface_);
      browser_view && browser_view->tab_strip_view()) {
    views::View* tab = browser_view->tab_strip_view()->GetTabAnchorView(
        first_unpinned_tab->GetHandle());
    is_tab_shrunk = IsTabShrunk(tab);
  } else if (const ui::TrackedElement* const tab_element =
                 FindTabElement(first_unpinned_tab->GetHandle())) {
    is_tab_shrunk = IsTabElementShrunk(tab_element, first_unpinned_tab);
  }

  if (is_tab_shrunk ||
      feature_engagement::kIPHVerticalTabstripTutorialMinTabsParam.Get() <
          feature_engagement::kIPHVerticalTabstripTutorialMinTabsParam
              .default_value) {
    BrowserUserEducationInterface::From(browser_window_interface_)
        ->MaybeShowFeaturePromo(
            feature_engagement::kIPHVerticalTabstripTutorialFeature);
  }
}

bool VerticalTabIphController::IsTabShrunk(const views::View* tab) const {
  if (!tab) {
    return false;
  }

  const int current_width = tab->width();
  const int standard_width = tab->GetPreferredSize().width();

  if (current_width <= 0 || standard_width <= 0) {
    return false;
  }

  const float shrinkage_ratio =
      static_cast<float>(current_width) / standard_width;
  return shrinkage_ratio < kTabShrinkageThreshold;
}

bool VerticalTabIphController::IsTabElementShrunk(
    const ui::TrackedElement* element,
    const tabs::TabInterface* tab) const {
  if (!element || !tab) {
    return false;
  }

  if (const auto* const view_el = element->AsA<views::TrackedElementViews>()) {
    return IsTabShrunk(view_el->view());
  }

  const int current_width = element->GetScreenBounds().width();
  const int standard_width = TabStyle::Get()->GetStandardWidth(tab->IsSplit());

  // TrackedElementWebUI::GetBoundsInWebContents() clamps widths < 1 to 1.
  if (current_width <= 1 || standard_width <= 0) {
    return false;
  }

  const float shrinkage_ratio =
      static_cast<float>(current_width) / standard_width;
  return shrinkage_ratio < kTabShrinkageThreshold;
}

const ui::TrackedElement* VerticalTabIphController::FindTabElement(
    tabs::TabHandle handle) const {
  auto* const browser_elements =
      BrowserElements::From(browser_window_interface_);
  if (!browser_elements) {
    return nullptr;
  }
  const std::string expected_id(tabs_api::NodeId::FromTabHandle(handle).Id());
  for (ui::TrackedElement* const element :
       browser_elements->GetAllElements(kTabElementId)) {
    if (element->GetSecondaryIdentifier() == expected_id) {
      return element;
    }
  }
  return nullptr;
}

// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"

#import "base/check_op.h"
#import "components/infobars/core/confirm_infobar_delegate.h"
#import "components/infobars/core/infobar.h"
#import "ios/chrome/browser/infobars/model/infobar_utils.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_state.h"
#import "ui/base/mojom/window_open_disposition.mojom-shared.h"

namespace {

infobars::InfoBarDelegate::NavigationDetails CreateNavigationDetails(
    web::NavigationItem* navigation_item,
    bool is_same_document,
    bool has_user_gesture) {
  infobars::InfoBarDelegate::NavigationDetails navigation_details;
  navigation_details.entry_id = navigation_item->GetUniqueID();
  const ui::PageTransition transition = navigation_item->GetTransitionType();
  navigation_details.is_navigation_to_different_page =
      ui::PageTransitionIsMainFrame(transition) && !is_same_document;
  // Default to false, since iOS callbacks do not specify if navigation was a
  // repace state navigation .
  navigation_details.did_replace_entry = false;
  navigation_details.is_reload =
      ui::PageTransitionCoreTypeIs(transition, ui::PAGE_TRANSITION_RELOAD);
  navigation_details.is_redirect = ui::PageTransitionIsRedirect(transition);
  navigation_details.is_form_submission =
      ui::PageTransitionCoreTypeIs(transition, ui::PAGE_TRANSITION_FORM_SUBMIT);
  navigation_details.has_user_gesture = has_user_gesture;
  return navigation_details;
}

}  // namespace

InfoBarManagerImpl::InfoBarManagerImpl(web::WebState* web_state)
    : web_state_(web_state) {
  web_state_->AddObserver(this);
}

InfoBarManagerImpl::~InfoBarManagerImpl() = default;

int InfoBarManagerImpl::GetActiveEntryID() {
  // Infobars belong to the displayed document, i.e. the last committed item.
  // During a browser-initiated navigation the visible item is the pending item,
  // but the outgoing document keeps running (and can add infobars) until that
  // navigation commits, so those infobars must expire on that commit.
  web::NavigationManager* navigation_manager =
      web_state_->GetNavigationManager();
  web::NavigationItem* item = navigation_manager->GetLastCommittedItem();
  if (!item && !web_state_->HasOpener()) {
    // Before the first commit there is no outgoing document, so infobars added
    // now belong to the in-flight navigation (e.g. a newly inserted tab). A
    // WebState with an opener is excluded because the opener can script the
    // initial empty document before the first commit; using ID 0 makes those
    // infobars expire on that commit.
    item = navigation_manager->GetVisibleItem();
  }
  return item ? item->GetUniqueID() : 0;
}

void InfoBarManagerImpl::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  DCHECK_EQ(web_state_, web_state);
  if (navigation_context->HasCommitted() &&
      web_state->GetNavigationManager()->GetLastCommittedItem()) {
    OnNavigation(CreateNavigationDetails(
        web_state->GetNavigationManager()->GetLastCommittedItem(),
        navigation_context->IsSameDocument(),
        navigation_context->HasUserGesture()));
  }
}

void InfoBarManagerImpl::WebStateDestroyed(web::WebState* web_state) {
  DCHECK_EQ(web_state_, web_state);

  // Detach from the WebState before it disappears.
  web_state_->RemoveObserver(this);

  // The WebState is going away; be aggressively paranoid and delete this
  // InfoBarManagerImpl lest other parts of the system attempt to add infobars
  // or use it otherwise during the destruction. As this is the equivalent of
  // "delete this", returning from this function is the only safe thing to do.
  web_state_->RemoveUserData(UserDataKey());
}

void InfoBarManagerImpl::OpenURL(const GURL& url,
                                 ui::mojom::WindowOpenDisposition disposition,
                                 const std::string& text_fragment) {
  web::WebState::OpenURLParams params(url, web::Referrer(), disposition,
                                      ui::PAGE_TRANSITION_LINK,
                                      /*is_renderer_initiated=*/false);
  if (!text_fragment.empty()) {
    params.internal_scroll_to_text_fragment = text_fragment;
  }
  web_state_->OpenURL(params);
}

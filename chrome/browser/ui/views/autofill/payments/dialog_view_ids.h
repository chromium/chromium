// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AUTOFILL_PAYMENTS_DIALOG_VIEW_IDS_H_
#define CHROME_BROWSER_UI_VIEWS_AUTOFILL_PAYMENTS_DIALOG_VIEW_IDS_H_

#include "components/autofill/core/browser/field_types.h"

// This defines an enumeration of IDs that can uniquely identify a view within
// the scope of various credit-card-related Autofill bubbles and dialogs.

namespace autofill {

enum DialogViewId : int {
  VIEW_ID_NONE = 0,

  // The following views are contained in SaveCardBubbleViews.
  MAIN_CONTENT_VIEW_LOCAL,   // The main content view for a local
                             // save bubble
  MAIN_CONTENT_VIEW_UPLOAD,  // The main content view for an upload
                             // save bubble
  LEGAL_MESSAGE_VIEW,        // The view containing terms of service and
                             // the privacy notice
  EXPIRATION_DATE_VIEW,      // Contains the dropdowns for expiration date
  USER_INFORMATION_VIEW,     // User avatar/display picture and email address.

  // The main content view for the save payment method and virtual card enroll
  // confirmation bubble.
  // TODO(crbug.com/524740910): Rename to a more generic name as more projects
  // (such as churned users) are using this.
  SAVE_PAYMENT_METHOD_AND_VIRTUAL_CARD_ENROLL_CONFIRMATION_BUBBLE_VIEWS,

  // The following are views::LabelButton objects (clickable).
  OK_BUTTON,            // Can say [Save], [Next], [Confirm],
                        // or [Done] depending on context
  CANCEL_BUTTON,        // Typically says [No thanks]
  MANAGE_IBANS_BUTTON,  // Typically says [Manage payments]

  // The following are views::Textfield objects.
  CARDHOLDER_NAME_TEXTFIELD,  // Used for cardholder name entry/confirmation
  NICKNAME_TEXTFIELD,         // Used for IBAN nickname entry/confirmation

  // The following are views::TooltipIcon objects.
  CARDHOLDER_NAME_TOOLTIP,  // Appears during cardholder name entry/confirmation
  UPLOAD_EXPLANATION_TOOLTIP,  // Appears for implicitly-syncing upload saves

  // The following are views::Combobox objects.
  EXPIRATION_DATE_DROPBOX_MONTH,
  EXPIRATION_DATE_DROPBOX_YEAR,

  // The following are views::Label objects.
  EXPIRATION_DATE_LABEL,  // Appears during save offer bubble
  NICKNAME_LABEL,         // Appears during manage saved IBAN bubble.
  DESCRIPTION_LABEL,      // Appears during save card and virtual card enroll
                          // confirmation bubble.

  // The following are views::StyledLabel objects.
  SETTINGS_LABEL,  // Appears in the mandatory reauth opt-in confirmation
                   // bubble.

  // The following are views::Throbber objects.
  LOADING_THROBBER,  // Appears during server card upload in save card offer
                     // bubble and during ongoing enrollment in virtual card
                     //  enroll bubble.

  // The following are views::ImageView objects.
  BUBBLE_TITLE_ICON,  // The icon created in a TitleWithIconAfterLabelView.
  GPAY_PILL_ICON,     // The GPay pill that appears to the right of upload card
                      // info.
};

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_VIEWS_AUTOFILL_PAYMENTS_DIALOG_VIEW_IDS_H_

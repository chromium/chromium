// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_PUBLIC_NAVIGATION_NAVIGATION_TYPE_H_
#define IOS_WEB_PUBLIC_NAVIGATION_NAVIGATION_TYPE_H_

namespace web {

// The type of the action that started a navigation. Mirrors
// `WKNavigationType`.
enum class NavigationType {
  // A link with an `href` attribute was activated.
  kLinkActivated,

  // A form was submitted.
  kFormSubmitted,

  // An item from the back-forward list was requested.
  kBackForward,

  // The page was reloaded.
  kReload,

  // A form was resubmitted, for example by going back, going forward, or
  // reloading.
  kFormResubmitted,

  // The navigation was started for any other reason, for example by a script
  // that sets `window.location`.
  kOther,
};

}  // namespace web

#endif  // IOS_WEB_PUBLIC_NAVIGATION_NAVIGATION_TYPE_H_

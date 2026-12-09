// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/tabs/public/tab_interface.h"

#include "build/blink_buildflags.h"
#include "components/tabs/public/tab_collection_types.h"

#if BUILDFLAG(USE_BLINK)
#include "content/public/browser/web_contents_user_data.h"  // nogncheck
#endif  // BUILDFLAG(USE_BLINK)

namespace tabs {

void TabDeleter::operator()(TabInterface* tab) const {
  if (tab) {
    tab->DeleteSelf();
  }
}

void TabInterface::DeleteSelf() {
  delete this;
}

#if BUILDFLAG(USE_BLINK)
TabLookupFromWebContents::TabLookupFromWebContents(
    content::WebContents* contents,
    tabs::TabInterface* tab_interface)
    : content::WebContentsUserData<TabLookupFromWebContents>(*contents),
      tab_interface_(tab_interface) {}

WEB_CONTENTS_USER_DATA_KEY_IMPL(TabLookupFromWebContents);

// static
TabInterface* TabInterface::GetFromContents(
    content::WebContents* web_contents) {
  return TabLookupFromWebContents::FromWebContents(web_contents)->model();
}

// static
const TabInterface* TabInterface::GetFromContents(
    const content::WebContents* web_contents) {
  return TabLookupFromWebContents::FromWebContents(web_contents)->model();
}

// static
TabInterface* TabInterface::MaybeGetFromContents(
    content::WebContents* web_contents) {
  TabLookupFromWebContents* lookup =
      TabLookupFromWebContents::FromWebContents(web_contents);
  if (!lookup) {
    return nullptr;
  }
  return lookup->model();
}

// static
const TabInterface* TabInterface::MaybeGetFromContents(
    const content::WebContents* web_contents) {
  const TabLookupFromWebContents* lookup =
      TabLookupFromWebContents::FromWebContents(web_contents);
  if (!lookup) {
    return nullptr;
  }
  return lookup->model();
}
#endif  // BUILDFLAG(USE_BLINK)

}  // namespace tabs

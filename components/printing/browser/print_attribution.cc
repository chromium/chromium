// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/printing/browser/print_attribution.h"

#include <utility>

#include "base/check.h"
#include "base/memory/weak_ptr.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"

namespace printing {

namespace {

// Attached to a non-tab `WebContents` to attribute its prints to a tab. Kept
// separate from general tab-association helpers so attribution is opt-in, and
// so a destroyed tab yields null rather than looking unattributed. Holds a
// `WeakPtr` because the `WebContents` can outlive the tab.
class PrintAttributionTab
    : public content::WebContentsUserData<PrintAttributionTab> {
 public:
  PrintAttributionTab(const PrintAttributionTab&) = delete;
  PrintAttributionTab& operator=(const PrintAttributionTab&) = delete;
  ~PrintAttributionTab() override = default;

  const tabs::TabInterface* tab() const { return tab_.get(); }

 private:
  friend WebContentsUserData;

  PrintAttributionTab(content::WebContents* contents,
                      base::WeakPtr<tabs::TabInterface> tab)
      : content::WebContentsUserData<PrintAttributionTab>(*contents),
        tab_(std::move(tab)) {}

  const base::WeakPtr<tabs::TabInterface> tab_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(PrintAttributionTab);

}  // namespace

void SetPrintAttributionTab(content::WebContents& non_tab_contents,
                            tabs::TabInterface& tab) {
  CHECK(!tabs::TabInterface::MaybeGetFromContents(&non_tab_contents));
  CHECK(!PrintAttributionTab::FromWebContents(&non_tab_contents));
  base::WeakPtr<tabs::TabInterface> weak_tab = tab.GetWeakPtr();
  CHECK(weak_tab);
  PrintAttributionTab::CreateForWebContents(&non_tab_contents,
                                            std::move(weak_tab));
}

content::WebContents* GetPrintAttributionContents(
    content::WebContents& contents) {
  if (auto* attribution = PrintAttributionTab::FromWebContents(&contents)) {
    const tabs::TabInterface* tab = attribution->tab();
    return tab ? tab->GetContents() : nullptr;
  }
  return &contents;
}

}  // namespace printing

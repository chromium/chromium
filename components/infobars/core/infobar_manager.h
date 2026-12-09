// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_INFOBARS_CORE_INFOBAR_MANAGER_H_
#define COMPONENTS_INFOBARS_CORE_INFOBAR_MANAGER_H_

#include <concepts>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/supports_user_data.h"
#include "components/infobars/core/infobar_delegate.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"

class GURL;
class TestInfoBar;

namespace infobars {

class InfoBar;

// Provides access to creating, removing and enumerating info bars
// attached to a tab.
class InfoBarManager : public base::SupportsUserData {
 public:
  // Observer class for infobar events.
  class Observer : public base::CheckedObserver {
   public:
    ~Observer() override;

    virtual void OnInfoBarAdded(InfoBar* infobar);
    virtual void OnInfoBarRemoved(InfoBar* infobar, bool animate);
    virtual void OnInfoBarReplaced(InfoBar* old_infobar, InfoBar* new_infobar);
    virtual void OnManagerWillBeDestroyed(InfoBarManager* manager);
  };

  InfoBarManager();

  InfoBarManager(const InfoBarManager&) = delete;
  InfoBarManager& operator=(const InfoBarManager&) = delete;

  ~InfoBarManager() override;

  // Adds the specified |infobar|, which already owns a delegate.
  //
  // If infobars are disabled for this tab, |infobar| is deleted immediately.
  // If the tab already has an infobar whose delegate returns true for
  // InfoBarDelegate::EqualsDelegate(infobar->delegate()), depending on the
  // value of |replace_existing|, |infobar| is either deleted immediately
  // without being added, or is added as replacement for the matching infobar.
  //
  // Returns the infobar if it was successfully added, or null if it wasn't
  // or an observer removed it again while being notified.
  template <typename T>
    requires std::derived_from<T, InfoBar>
  T* AddInfoBar(std::unique_ptr<T> infobar, bool replace_existing = false) {
    return static_cast<T*>(
        AddInfoBarInternal(std::move(infobar), replace_existing));
  }

  // Removes the specified |infobar|.  This in turn may close immediately or
  // animate closed; at the end the infobar will delete itself.
  //
  // If infobars are disabled for this tab, this will do nothing, on the
  // assumption that the matching AddInfoBar() call will have already deleted
  // the infobar (see above).
  virtual void RemoveInfoBar(InfoBar* infobar);

  // Removes all the infobars.
  void RemoveAllInfoBars(bool animate);

  // Replaces one infobar with another, without any animation in between.  This
  // will result in |old_infobar| being synchronously deleted.
  //
  // If infobars are disabled for this tab, |new_infobar| is deleted immediately
  // without being added, and nothing else happens.
  //
  // Returns the new infobar if it was successfully added.
  //
  // NOTE: This does not perform any EqualsDelegate() checks like AddInfoBar().
  template <typename T>
    requires std::derived_from<T, InfoBar>
  T* ReplaceInfoBar(InfoBar* old_infobar, std::unique_ptr<T> new_infobar) {
    return static_cast<T*>(
        ReplaceInfoBarInternal(old_infobar, std::move(new_infobar)));
  }

  // Returns managed infobars.
  const std::vector<raw_ptr<InfoBar>>& infobars() const { return infobars_; }

  // Must be called when a navigation happens.
  void OnNavigation(const InfoBarDelegate::NavigationDetails& details);

  void AddObserver(Observer* obs);
  void RemoveObserver(Observer* obs);

  bool animations_enabled() const { return animations_enabled_; }

  // Returns the active entry ID.
  virtual int GetActiveEntryID() = 0;

  // Opens a URL according to the specified |disposition|.
  // `text_fragment` is an optional text fragment to scroll to.
  virtual void OpenURL(const GURL& url,
                       ui::mojom::WindowOpenDisposition disposition,
                       const std::string& text_fragment) = 0;

  // Opens a URL according to the specified `disposition`.
  void OpenURL(const GURL& url, ui::mojom::WindowOpenDisposition disposition) {
    OpenURL(url, disposition, std::string());
  }

  bool ShouldHideInFullscreen() const;

 protected:
  void set_animations_enabled(bool animations_enabled) {
    animations_enabled_ = animations_enabled;
  }

  bool ShouldShowInfoBar(const InfoBar* infobar) const;

 private:
  friend class ::TestInfoBar;

  InfoBar* AddInfoBarInternal(std::unique_ptr<InfoBar> infobar,
                              bool replace_existing = false);

  InfoBar* ReplaceInfoBarInternal(InfoBar* old_infobar,
                                  std::unique_ptr<InfoBar> new_infobar);

  // InfoBars associated with this InfoBarManager. We own these pointers.
  // However, this is not a vector of unique_ptr, because we don't delete the
  // infobars directly once they've been added to this; instead, when we're
  // done with an infobar, we instruct it to delete itself and then orphan it.
  // See RemoveInfoBarInternal().
  using InfoBars = std::vector<raw_ptr<InfoBar>>;

  void RemoveInfoBarInternal(InfoBar* infobar, bool animate);

  InfoBars infobars_;
  bool animations_enabled_ = true;
  const bool infobars_enabled_ = true;

  // `RemoveInfoBarInternal()` and `ReplaceInfoBarInternal()` explicitly mutate
  // `infobars_` prior to notifying so observers may re-entrantly call
  // `AddInfoBar()`, `RemoveInfoBar()`, or `ReplaceInfoBar()`.
  base::ObserverList<Observer,
                     /*check_empty=*/true,
                     base::ObserverListReentrancyPolicy::kAllowReentrancy>
      observer_list_;
};

}  // namespace infobars

#endif  // COMPONENTS_INFOBARS_CORE_INFOBAR_MANAGER_H_

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_HEADLESS_WEB_CONTENTS_MANAGER_H_
#define CHROME_BROWSER_ACTOR_HEADLESS_WEB_CONTENTS_MANAGER_H_

#include <memory>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/types/pass_key.h"
#include "content/public/browser/web_contents_delegate.h"
#include "ui/gfx/geometry/size.h"

namespace content {
class BrowserContext;
class JavaScriptDialogManager;
class WebContents;
}  // namespace content

namespace actor {

class ChromeActorSurfaceRegistryDelegate;
class HeadlessPageHost;

// Central class responsible for creating and owning headless WebContents, i.e.
// WebContents that are not attached to a tab or a browser window.
//
// A headless page can't close itself: window.close() is ignored. It lives
// until ActorSurfaceRegistry destroys it through Destroy(), or until this
// manager is destroyed.
class HeadlessWebContentsManager : public content::WebContentsDelegate {
 public:
  explicit HeadlessWebContentsManager(content::BrowserContext* browser_context);
  HeadlessWebContentsManager(const HeadlessWebContentsManager&) = delete;
  HeadlessWebContentsManager& operator=(const HeadlessWebContentsManager&) =
      delete;
  ~HeadlessWebContentsManager() override;

  // The viewport size of every headless `WebContents`.
  static constexpr gfx::Size kViewportSize = {1280, 800};

  // Creates a headless WebContents owned by this manager. Only the registry
  // calls this, through its delegate, so every headless page has a surface and
  // can be destroyed through Destroy(). The returned pointer stays valid until
  // Destroy() or TakeContents() is called for it.
  content::WebContents* Create(
      base::PassKey<ChromeActorSurfaceRegistryDelegate>);

  // Destroys `contents`, which must be owned by this manager. Only the registry
  // calls this, through its delegate, after it has dropped the surface backed
  // by `contents`, so a surface never outlives its page.
  void Destroy(content::WebContents* contents,
               base::PassKey<ChromeActorSurfaceRegistryDelegate>);

  // Hands ownership of `contents` to the caller without destroying it, e.g. to
  // insert it into a tab. This manager stops being its delegate. `contents`
  // must be owned by this manager.
  [[nodiscard]] std::unique_ptr<content::WebContents> TakeContents(
      content::WebContents* contents);

  // Called during demotion. Takes ownership of `contents` and becomes its
  // delegate.
  void AdoptContents(std::unique_ptr<content::WebContents> contents);

  // Returns whether this manager owns `contents`.
  bool Contains(const content::WebContents* contents) const;

  content::BrowserContext* browser_context() const { return browser_context_; }

  // content::WebContentsDelegate:
  // Intentionally does not destroy `source`: a headless page outlives
  // window.close() and is destroyed only through Destroy().
  void CloseContents(content::WebContents* source) override;
  content::JavaScriptDialogManager* GetJavaScriptDialogManager(
      content::WebContents* source) override;

 private:
  // A headless page and what keeps it rendering.
  struct HeadlessPage {
    explicit HeadlessPage(std::unique_ptr<content::WebContents> contents);
    HeadlessPage(HeadlessPage&&) noexcept;
    HeadlessPage& operator=(HeadlessPage&&) noexcept;
    ~HeadlessPage();

    std::unique_ptr<content::WebContents> contents;
    std::unique_ptr<HeadlessPageHost> host;
  };

  // Returns the page for `contents`, which must be owned by this manager.
  std::vector<HeadlessPage>::iterator FindPage(
      const content::WebContents* contents);

  // The context in which all headless WebContents are created.
  const raw_ptr<content::BrowserContext> browser_context_;
  // The headless pages owned by this manager.
  std::vector<HeadlessPage> pages_;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_HEADLESS_WEB_CONTENTS_MANAGER_H_

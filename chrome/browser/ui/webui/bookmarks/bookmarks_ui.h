// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_UI_H_
#define CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_UI_H_

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "components/browser_apis/bookmarks/bookmarks_api.mojom.h"
#include "content/public/browser/webui_config.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "ui/base/resource/resource_scale_factor.h"
#include "ui/webui/mojo_web_ui_controller.h"

namespace base {
class RefCountedMemory;
}

class BookmarksUIPlatformDelegate;

class BookmarksUIConfig : public content::WebUIConfig {
 public:
  BookmarksUIConfig();
  ~BookmarksUIConfig() override;

  // content::WebUIConfig:
  std::unique_ptr<content::WebUIController> CreateWebUIController(
      content::WebUI* web_ui,
      const GURL& url) override;
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
};

class BookmarksUI : public ui::MojoWebUIController {
 public:
  explicit BookmarksUI(content::WebUI* web_ui);

  BookmarksUI(const BookmarksUI&) = delete;
  BookmarksUI& operator=(const BookmarksUI&) = delete;

  ~BookmarksUI() override;

  void BindInterface(
      mojo::PendingReceiver<bookmarks_api::mojom::BookmarksService> receiver);

  static scoped_refptr<base::RefCountedMemory> GetFaviconResourceBytes(
      ui::ResourceScaleFactor scale_factor);

 private:
  std::unique_ptr<BookmarksUIPlatformDelegate> platform_delegate_;

  WEB_UI_CONTROLLER_TYPE_DECL();
};

#endif  // CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_UI_H_

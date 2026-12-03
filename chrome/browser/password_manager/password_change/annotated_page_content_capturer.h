// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_PASSWORD_CHANGE_ANNOTATED_PAGE_CONTENT_CAPTURER_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_PASSWORD_CHANGE_ANNOTATED_PAGE_CONTENT_CAPTURER_H_

#include <memory>

#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/types/strong_alias.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"

namespace content {
class WebContents;
}

class AnnotatedPageContentCapturer {
 public:
  using RedactSubframes = base::StrongAlias<class RedactSubframesTag, bool>;

  struct Options {
    Options(blink::mojom::AIPageContentOptionsPtr page_content_options,
            RedactSubframes redact_subframes);
    Options(Options&&);
    Options& operator=(Options&&);
    ~Options();

    blink::mojom::AIPageContentOptionsPtr page_content_options;
    // When true (and `kPasswordChangeRedactSubframes` is enabled), all iframe
    // subtrees are redacted and `popup_window` is cleared unless its opener
    // matches the primary main frame.
    RedactSubframes redact_subframes;
  };

  virtual ~AnnotatedPageContentCapturer() = default;

  using GetAIPageContentFunction =
      base::RepeatingCallback<void(content::WebContents*,
                                   blink::mojom::AIPageContentOptionsPtr,
                                   optimization_guide::OnAIPageContentDone)>;

  using FactoryCallback =
      base::RepeatingCallback<std::unique_ptr<AnnotatedPageContentCapturer>(
          content::WebContents*,
          Options,
          optimization_guide::OnAIPageContentDone)>;

  // Captures the annotated page content of `web_contents`, which must not be
  // null, asynchronously once it isn't loading, retrying a few times on
  // failure. A later load restarts an in-progress capture. `callback` runs at
  // most once and never runs if the returned capturer or `web_contents` is
  // destroyed first.
  static std::unique_ptr<AnnotatedPageContentCapturer> Create(
      content::WebContents* web_contents,
      Options options,
      optimization_guide::OnAIPageContentDone callback);

#if defined(UNIT_TEST)
  static void SetFactoryForTesting(FactoryCallback factory) {
    GetFactory() = std::move(factory);
  }
#endif

 private:
  static FactoryCallback& GetFactory();
};

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_PASSWORD_CHANGE_ANNOTATED_PAGE_CONTENT_CAPTURER_H_

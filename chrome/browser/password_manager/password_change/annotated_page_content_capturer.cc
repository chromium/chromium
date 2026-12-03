// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/password_change/annotated_page_content_capturer.h"

#include <utility>

#include "base/functional/bind.h"
#include "chrome/browser/password_manager/password_change/annotated_page_content_capturer_impl.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"

AnnotatedPageContentCapturer::Options::Options(
    blink::mojom::AIPageContentOptionsPtr page_content_options,
    RedactSubframes redact_subframes)
    : page_content_options(std::move(page_content_options)),
      redact_subframes(redact_subframes) {}

AnnotatedPageContentCapturer::Options::Options(Options&&) = default;

AnnotatedPageContentCapturer::Options&
AnnotatedPageContentCapturer::Options::operator=(Options&&) = default;

AnnotatedPageContentCapturer::Options::~Options() = default;

// static
AnnotatedPageContentCapturer::FactoryCallback&
AnnotatedPageContentCapturer::GetFactory() {
  static base::NoDestructor<FactoryCallback> factory;
  return *factory;
}

std::unique_ptr<AnnotatedPageContentCapturer>
AnnotatedPageContentCapturer::Create(
    content::WebContents* web_contents,
    Options options,
    optimization_guide::OnAIPageContentDone callback) {
  auto& factory = GetFactory();
  if (factory) {
    return factory.Run(web_contents, std::move(options), std::move(callback));
  }
  return std::make_unique<AnnotatedPageContentCapturerImpl>(
      web_contents, std::move(options), std::move(callback),
      base::BindRepeating(&optimization_guide::GetAIPageContent));
}

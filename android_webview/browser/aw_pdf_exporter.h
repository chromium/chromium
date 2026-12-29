// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_AW_PDF_EXPORTER_H_
#define ANDROID_WEBVIEW_BROWSER_AW_PDF_EXPORTER_H_

#include <stdint.h>

#include "android_webview/browser_jni_headers/AwPdfExporter_shared_jni.h"
#include "base/memory/raw_ptr.h"
#include "printing/buildflags/buildflags.h"
#include "third_party/jni_zero/jni_zero.h"

#if BUILDFLAG(ENABLE_PRINTING)
#include "printing/page_range.h"
#endif

namespace content {
class WebContents;
}

namespace printing {
class PrintSettings;
}

namespace android_webview {

// Native companion to Java AwPdfExporter.
// Owned by native AwContents, which lazy-instantiates this object when
// instructed to by the Java side.
//
// The Java AwPdfExporter holds a pointer to this native component but is not
// responsible for its lifetime.
// The Java AwPdfExporter is similarly owned by the Java AwContents.
//
// Lifetime: WebView
class AwPdfExporter {
 public:
  AwPdfExporter(JNIEnv* env,
                jni_zero::JavaRef<JAwPdfExporter> obj,
                content::WebContents* web_contents);

  AwPdfExporter(const AwPdfExporter&) = delete;
  AwPdfExporter& operator=(const AwPdfExporter&) = delete;

  ~AwPdfExporter();

  void ExportToPdf(JNIEnv* env,
                   jni_zero::JavaRef<JAwPdfExporter> obj,
                   int fd,
                   jni_zero::JavaRef<JArray<int32_t>> pages,
                   jni_zero::JavaRef<JCancellationSignal> cancel_signal);

 private:
#if BUILDFLAG(ENABLE_PRINTING)
  std::unique_ptr<printing::PrintSettings> CreatePdfSettings(
      JNIEnv* env,
      jni_zero::JavaRef<JAwPdfExporter> obj,
      const printing::PageRanges& page_ranges);
#endif
  void DidExportPdf(int page_count);

  jni_zero::ScopedJavaGlobalWeakRef<JAwPdfExporter> java_ref_;
  raw_ptr<content::WebContents> web_contents_;
};

}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_AW_PDF_EXPORTER_H_

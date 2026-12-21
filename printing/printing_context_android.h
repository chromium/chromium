// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PRINTING_PRINTING_CONTEXT_ANDROID_H_
#define PRINTING_PRINTING_CONTEXT_ANDROID_H_

#include <string>

#include "printing/mojom/print.mojom.h"
#include "printing/printing_context.h"
#include "printing/printing_jni_headers/PrintingContext_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace ui {
class WindowAndroid;
}

namespace printing {

// Android subclass of PrintingContext. This class communicates with the
// Java side through JNI.
class COMPONENT_EXPORT(PRINTING) PrintingContextAndroid
    : public PrintingContext {
 public:
  explicit PrintingContextAndroid(Delegate* delegate);
  PrintingContextAndroid(const PrintingContextAndroid&) = delete;
  PrintingContextAndroid& operator=(const PrintingContextAndroid&) = delete;
  ~PrintingContextAndroid() override;

  // Called when the page is successfully written to a PDF using the file
  // descriptor specified, or when the printing operation failed. On success,
  // the PDF has `page_count` pages. Non-positive `page_count` indicates
  // failure.
  static void PdfWritingDone(int page_count, ui::WindowAndroid* window);

  // Returns true if the system print dialog took the job, i.e. if a teardown
  // callback (PdfWritingDone()/finishPrint()) can be expected to follow.
  static bool StartPrint(ui::WindowAndroid* window,
                         jni_zero::JavaRef<JPrintable> printable,
                         int render_process_id,
                         int render_frame_id);

  // PrintingContext implementation.
  void AskUserForSettings(int max_pages,
                          bool has_selection,
                          bool is_scripted,
                          PrintSettingsCallback callback) override;
  mojom::ResultCode UseDefaultSettings() override;
  gfx::Size GetPdfPaperSizeDeviceUnits() override;
  mojom::ResultCode UpdatePrinterSettings(
      const PrinterSettings& printer_settings) override;
  mojom::ResultCode NewDocument(const std::u16string& document_name) override;
  mojom::ResultCode PrintDocument(const MetafilePlayer& metafile,
                                  const PrintSettings& settings,
                                  uint32_t num_pages) override;
  mojom::ResultCode DocumentDone() override;
  void Cancel() override;
  void ReleaseContext() override;
  printing::NativeDrawingContext context() const override;
};

}  // namespace printing

#endif  // PRINTING_PRINTING_CONTEXT_ANDROID_H_

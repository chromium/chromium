---
name: pdf/assert-pdfium-c-api-success
description: >-
  When invoking fallible PDFium C API functions that return FPDF_BOOL or
  populate out-parameters, wrap caller-controlled invariants in CHECK(...) or
  handle failures explicitly on untrusted input.
rubric: correctness
severity: should_fix
---

**Rule.** When invoking fallible PDFium C API functions (such as
`FPDFFont_GetAscent`, `FPDFPageObj_TransformF`, `FPDFText_SetCharcodes`, or
`FPDFPage_InsertObject`) that return a boolean indicating success or populate
out-parameters, handle failures explicitly (e.g., `if (!...)`) when processing
untrusted PDF input, or wrap the call in `CHECK(...)` when failure violates a
caller-controlled invariant. Do not ignore return values or assume PDFium C API
calls succeed unconditionally without verifying success.

Not a violation: `FORM_*` UI event and focus calls (such as `FORM_OnFocus()`,
`FORM_OnLButtonDown()`, `FORM_OnMouseMove()`), where `FALSE` indicates the
event was not handled rather than an error and `pdfium_engine.cc` intentionally
ignores the return value.

**Why.** PDFium C API functions return a boolean status (`FPDF_BOOL`) to signal
success or failure. Ignoring return values risks operating on uninitialized
out-parameters or corrupted state, while using `CHECK()` on untrusted PDF input
turns malformed files into renderer crashes.

## Examples

Bad:

```cpp
// Bad: Ignoring return values risks uninitialized out-parameters or uninserted objects
float ascent;
FPDFFont_GetAscent(font, css_font_size, &ascent);

FPDFText_SetCharcodes(text_object.get(), item.glyphs.data(), item.glyphs.size());
FPDFPageObj_TransformF(text_object.get(), &matrix);
FPDFPage_InsertObject(page, text_object.release());
```

Good:

```cpp
// Good: Check return value explicitly on untrusted input, or CHECK() on
// caller-controlled invariants:
float ascent;
if (!FPDFFont_GetAscent(font, css_font_size, &ascent)) {
  return false;
}

CHECK(FPDFText_SetCharcodes(text_object.get(), item.glyphs.data(),
                            item.glyphs.size()));
CHECK(FPDFPageObj_TransformF(text_object.get(), &matrix));
CHECK(FPDFPage_InsertObject(page, text_object.release()));
```

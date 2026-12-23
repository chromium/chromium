---
name: pdf/generate-pdf-test-assets-from-templates
description: >-
  When adding new PDF test files under pdf/, construct a minimal human-readable
  .in template and generate the companion .pdf with fixup_pdf_template.py.
rubric: readability
severity: should_fix
---

**Rule.** When adding new PDF test files under `pdf/`, construct a minimal
human-readable `.in` template specifying page dimensions (`/MediaBox`) and
drawing operations. Generate the companion `.pdf` file using
`third_party/pdfium/testing/tools/fixup_pdf_template.py`, and check in both the
`.in` template and the generated `.pdf` file rather than checking in opaque
binary PDFs.

Not a violation: Blank or metadata-only templates without drawing operations, or
fixtures that `fixup_pdf_template.py` cannot easily express (such as encrypted
or linearized PDFs).

**Why.** Test PDF assets must be small, deterministic, and maintainable.
Authoring test fixtures as human-readable `.in` templates with simple vector
commands keeps repository size small, makes document structure and geometry
inspectable in code reviews, and simplifies future modifications.

## Examples

Bad:

```text
Checking in an opaque binary PDF directly into the test data directory:
pdf/test/data/test_asset.pdf (opaque binary file without an accompanying .in template)
```

Good:

```text
# 1. Create a minimal template file (pdf/test/data/test_asset.in):
{{header}}
{{object 1 0}} <<
  /Type /Catalog
  /Pages 2 0 R
>>
endobj
{{object 2 0}} <<
  /Type /Pages
  /MediaBox [0 0 595 842]
  /Count 1
  /Kids [3 0 R]
>>
endobj
{{object 3 0}} <<
  /Type /Page
  /Parent 2 0 R
  /Contents 4 0 R
>>
endobj
{{object 4 0}} <<
  {{streamlen}}
>>
stream
0 0 100 100 re f
endstream
endobj
{{xref}}
{{trailer}}
{{startxref}}
%%EOF

# 2. Generate the PDF asset:
# python3 third_party/pdfium/testing/tools/fixup_pdf_template.py pdf/test/data/test_asset.in
# 3. Check in both test_asset.in and test_asset.pdf.
```

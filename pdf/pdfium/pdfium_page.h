// Copyright 2010 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PDF_PDFIUM_PDFIUM_PAGE_H_
#define PDF_PDFIUM_PDFIUM_PAGE_H_

#include <stdint.h>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "pdf/accessibility_structs.h"
#include "pdf/page_orientation.h"
#include "pdf/ui/thumbnail.h"
#include "services/screen_ai/buildflags/buildflags.h"
#include "third_party/pdfium/public/cpp/fpdf_scopers.h"
#include "third_party/pdfium/public/fpdf_doc.h"
#include "third_party/pdfium/public/fpdf_formfill.h"
#include "third_party/pdfium/public/fpdf_text.h"
#include "third_party/pdfium/public/fpdfview.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/transform.h"

class SkBitmap;

namespace gfx {
class Point;
}  // namespace gfx

namespace chrome_pdf {

class PDFiumEngine;
class PdfRect;

// Wrapper around a page from the document.
class PDFiumPage {
 public:
  // Prevents FPDF_PAGE unloading.
  class ScopedPageUnloadPreventer {
   public:
    explicit ScopedPageUnloadPreventer(PDFiumPage* page);
    ScopedPageUnloadPreventer(const ScopedPageUnloadPreventer& that);
    ScopedPageUnloadPreventer& operator=(const ScopedPageUnloadPreventer& that);
    ~ScopedPageUnloadPreventer();

   private:
    raw_ptr<PDFiumPage> page_;
  };

  // Prevents FPDF_TEXTPAGE unloading.
  class ScopedTextPageUnloadPreventer {
   public:
    explicit ScopedTextPageUnloadPreventer(PDFiumPage* page);
    ScopedTextPageUnloadPreventer(const ScopedTextPageUnloadPreventer&) =
        delete;
    ScopedTextPageUnloadPreventer& operator=(
        const ScopedTextPageUnloadPreventer&) = delete;
    ~ScopedTextPageUnloadPreventer();

   private:
    const raw_ptr<PDFiumPage> page_;
  };

  PDFiumPage(PDFiumEngine* engine, uint32_t i);
  PDFiumPage(const PDFiumPage&) = delete;
  PDFiumPage& operator=(const PDFiumPage&) = delete;
  PDFiumPage(PDFiumPage&& that) = delete;
  PDFiumPage& operator=(PDFiumPage&& that) = delete;
  ~PDFiumPage();

  base::WeakPtr<PDFiumPage> GetWeakPtr() { return weak_factory_.GetWeakPtr(); }
  void InvalidateWeakPtrs() { weak_factory_.InvalidateWeakPtrs(); }

  // Unloads the PDFium data for this page from memory. Returns true if the
  // unload happened, or false if an unload preventer blocked it.
  bool Unload();

  // Gets the FPDF_PAGE for this page, loading and parsing it if necessary.
  FPDF_PAGE GetPage();

  // Returns FPDF_TEXTPAGE for the page, loading and parsing it if necessary.
  FPDF_TEXTPAGE GetTextPage();

  // Gets the number of characters in the page. Returns -1 on error.
  int GetCharCount();

  // Resets loaded text and loads it again.
  void ReloadTextPage();

  // Get all the chars from the page.
  std::vector<AccessibilityCharInfo> GetCharInfo();

  // Returns a copy of the structure tree which describes the logical
  // organization of the current PDF page, if present.
  std::unique_ptr<AccessibilityStructureElement> GetStructureTree();

  // Gets all the text runs from the page.
  std::vector<AccessibilityTextRunInfo> GetTextRunInfo();

  // Returns the text run that contains `char_index`. Return a filled out
  // AccessibilityTextRunInfo on success or std::nullopt on failure. e.g. When
  // `char_index` is out of bounds.
  std::optional<AccessibilityTextRunInfo> GetTextRunInfoAt(int char_index);

  // Get a unicode character from the page.
  uint32_t GetCharUnicode(int char_index);

  // Returns whether the char at `char_index` is a line break that PDFium
  // inserted between lines, i.e. a generated '\r' or '\n'.
  bool IsSynthesizedNewline(int char_index);

  // Get the bounds of a character in page pixels.
  gfx::RectF GetCharBounds(int char_index);

  // Get the loose bounds of a character in points. Unlike the bounds above,
  // they do not depend on the shape of the character's glyph. `char_index` must
  // be the index of a character on this page, and the page must be available.
  PdfRect GetCharLooseBounds(int char_index);

  // Get the bounds of the page with the crop box applied, in page pixels.
  gfx::RectF GetCroppedRect();

  // Get the bounding box of the page in page pixels. The bounding box is the
  // largest rectangle containing all visible content in the effective crop box.
  // If the bounding box can't be calculated, returns the effective crop box.
  // The resulting bounding box is relative to the effective crop box.
  gfx::RectF GetBoundingBox();

  // Returns if the character at `char_index` is within `page_bounds`.
  bool IsCharInPageBounds(int char_index, const gfx::RectF& page_bounds);

  // For all the links on the page, get their urls, underlying text ranges and
  // bounding boxes.
  std::vector<AccessibilityLinkInfo> GetLinkInfo();

  // For all the images on the page, get their alt texts and bounding boxes.
  std::vector<AccessibilityImageInfo> GetImageInfo();

  // Returns the indices of image objects.
  std::vector<int> GetImageObjectIndices();

  // Returns the image as rendered on the page (preserving its PDF transform,
  // aspect ratio, clip path, alpha channel, and page rotation) as a 32-bit
  // bitmap, scaled up to preserve the original image's resolution and capped at
  // `max_image_dimension`.
  SkBitmap GetImageBitmap(int page_object_index, uint32_t max_image_dimension);

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  // Returns if the page has images.
  bool HasImages();

  // Returns the image in raw pixel space as a 32-bit bitmap format for OCR.
  // The image dimensions will be at most `max_image_dimension`.
  SkBitmap GetImageForOcr(int page_object_index, uint32_t max_image_dimension);

  // Called to inform PDFiumPage that OCR operations performed on this page
  // added text into the page or not.
  // May only be called once per PDFiumPage instance.
  void OnSearchifyGotOcrResult(bool added_text);

  // Returns if Searchify has run on the page, regardless of whether it added
  // any text to the page or not.
  bool IsPageSearchified() const;

  // Returns if it is safe to call `ReloadTextPage()`.
  bool CanReloadTextPage() const;
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)

  // For all the highlights on the page, get their underlying text ranges and
  // bounding boxes.
  std::vector<AccessibilityHighlightInfo> GetHighlightInfo();

  // For all the graphics (diagrams containing both graphical primitives and
  // text) on the page, get their underlying text ranges and bounding boxes,
  // sorted by text run index.
  std::vector<AccessibilityFormGraphicInfo> GetFormGraphicInfo();

  // Returns the straight line segments stroked by the page's top-level path
  // objects, such as table borders.
  std::vector<AccessibilityLineSegment> GetLineSegmentInfo();

  // Returns the bounds of the axis-aligned rectangles filled by the page's
  // top-level fill-only path objects, such as table borders drawn as thin
  // filled rectangles, in the same pixel coordinates as text runs.
  std::vector<gfx::RectF> GetFilledRectInfo();

  // Returns the size limits exceeded while finding the page's line segments and
  // filled rectangles. Callers must call `GetLineSegmentInfo()` and
  // `GetFilledRectInfo()` first.
  AccessibilitySegmentLimitsExceeded GetSegmentLimitsExceeded() const;

  enum Area {
    NONSELECTABLE_AREA,
    TEXT_AREA,       // Area contains regular, selectable text not
                     // within form fields.
    WEBLINK_AREA,    // Area is a hyperlink.
    DOCLINK_AREA,    // Area is a link to a different part of the same
                     // document.
    FORM_TEXT_AREA,  // Area is a form text field or form combobox text
                     // field.
  };

  struct LinkTarget {
    LinkTarget();
    LinkTarget(const LinkTarget& other);
    ~LinkTarget();

    // Valid for WEBLINK_AREA only.
    std::string url;

    // Valid for DOCLINK_AREA only.
    int page;
    // Valid for DOCLINK_AREA only. From the top-left of the page.
    std::optional<float> x_in_pixels;
    std::optional<float> y_in_pixels;
    // Valid for DOCLINK_AREA only.
    std::optional<float> zoom;
  };

  // Given a `link_index`, returns the type of underlying area and the link
  // target. `target` must be valid. Returns NONSELECTABLE_AREA if
  // `link_index` is invalid.
  Area GetLinkTargetAtIndex(int link_index, LinkTarget* target);

  // Returns link type and fills target associated with a link. Returns
  // NONSELECTABLE_AREA if link detection failed.
  Area GetLinkTarget(FPDF_LINK link, LinkTarget* target);

  // Fills the output params with the PDF coordinates and the zoom value of the
  // destination.
  void GetPageDestinationTarget(FPDF_DEST destination,
                                std::optional<float>* dest_x,
                                std::optional<float>* dest_y,
                                std::optional<float>* zoom_value);

  // For a named destination with "XYZ" view fit type, pre-processes the PDF
  // x/y coordinate in case it's out of the range of the page dimension. Then
  // transform it to a screen coordinate.
  float PreProcessAndTransformInPageCoordX(float x);
  float PreProcessAndTransformInPageCoordY(float y);

  // Transforms an (x, y) position in PDF coordinates to screen coordinates.
  gfx::PointF TransformPageToScreenXY(const gfx::PointF& xy);

  // Transforms an PDF x coordinate to its value in screen coordinates.
  float TransformPageToScreenX(float x);

  // Transforms an PDF y coordinate to its value in screen coordinates.
  float TransformPageToScreenY(float y);

  // Given a point in this page in PDF coordinates, returns the area type, or
  // `NONSELECTABLE_AREA` if the area type cannot be determined.
  //
  // Also writes to the following non-optional out-parameters:
  // - `char_index`, if `point` is near a character.
  // - `char_bounds`, if `char_index` is valid.
  // - `form_type, if `point` is over a form.
  // - `target`, if the area is `WEBLINK_AREA` or `DOCLINK_AREA`.
  Area GetCharInfo(const gfx::PointF& point,
                   int* char_index,
                   PdfRect* char_bounds,
                   int* form_type,
                   LinkTarget* target);

  // Converts a form type to its corresponding Area.
  static Area FormTypeToArea(int form_type);

  // Returns true if the given `char_index` lies within the character range
  // of the page.
  bool IsCharIndexInBounds(int char_index);

  // Given a rectangle in PDF coordinates, computes the range of continuous
  // characters which lie inside that rectangle. Returns false without
  // modifying the out parameters if no character lies inside the rectangle.
  bool GetUnderlyingTextRangeForRect(const gfx::RectF& rect,
                                     int* start_index,
                                     int* char_len);

  // Converts from PDF coordinates to screen coordinates.
  gfx::Rect PageToScreen(const gfx::Point& page_point,
                         double zoom,
                         const PdfRect& rect,
                         PageOrientation orientation) const;
  gfx::Rect PageToScreen(const gfx::Point& page_point,
                         double zoom,
                         double left,
                         double top,
                         double right,
                         double bottom,
                         PageOrientation orientation) const;

  // Sets the callbacks for sending the thumbnail.
  void RequestThumbnail(float device_pixel_ratio,
                        SendThumbnailCallback send_callback);

  // Generates a page thumbnail accommodating a specific `device_pixel_ratio`.
  Thumbnail GenerateThumbnail(float device_pixel_ratio);

  uint32_t index() const { return index_; }

  const gfx::Rect& rect() const { return rect_; }
  void set_rect(const gfx::Rect& r) { rect_ = r; }

  // Availability is a one-way transition: A page can become available, but it
  // cannot become unavailable (unless deleted entirely).
  bool available() const { return available_; }
  void MarkAvailable();

  void set_calculated_links(bool calculated_links) {
    calculated_links_ = calculated_links;
  }

  FPDF_PAGE page() const { return page_.get(); }
  FPDF_TEXTPAGE text_page() const { return text_page_.get(); }

 private:
  friend class PDFiumPageLinkTest;
  friend class PDFiumTestBase;

  FRIEND_TEST_ALL_PREFIXES(PDFiumPageHeuristicEnhancementsTest,
                           AnnotLinkReplacesDuplicateWebLink);
  FRIEND_TEST_ALL_PREFIXES(PDFiumPageHighlightTest, PopulateHighlights);
  FRIEND_TEST_ALL_PREFIXES(PDFiumPageImageForOcrTest, LowResolutionImage);
  FRIEND_TEST_ALL_PREFIXES(PDFiumPageImageForOcrTest, HighResolutionImage);
  FRIEND_TEST_ALL_PREFIXES(PDFiumPageImageForOcrTest, RotatedPage);
  FRIEND_TEST_ALL_PREFIXES(PDFiumPageImageForOcrTest, NonImage);
  FRIEND_TEST_ALL_PREFIXES(PDFiumPageImageTest, ImagesWithAltText);
  FRIEND_TEST_ALL_PREFIXES(PDFiumPageImageTest, TextAndImagesWithAltText);
  FRIEND_TEST_ALL_PREFIXES(PDFiumPageLinkTest, AnnotLinkGeneration);
  FRIEND_TEST_ALL_PREFIXES(PDFiumPageLinkTest, GetLinkTarget);
  FRIEND_TEST_ALL_PREFIXES(PDFiumPageLinkTest, GetUTF8LinkTarget);
  FRIEND_TEST_ALL_PREFIXES(PDFiumPageLinkTest, LinkGeneration);

  // Key: Marked content id for the text element as specified in the struct
  //      tree.
  // Value: A list of indices in the `text_runs_` vector.
  using MarkedContentIdToTextRunInfoMap = std::map<int, std::vector<size_t>>;

  // Key: Marked content id for the image element as specified in the struct
  //      tree.
  // Value: Index of the image in the `images_` vector.
  using MarkedContentIdToImageMap = std::map<int, size_t>;

  struct Link {
    Link();
    Link(const Link& that);
    ~Link();

    // Represents start index of underlying text range. Should be -1 if the link
    // is not over text.
    int32_t start_char_index = -1;
    // Represents the number of characters that the link overlaps with.
    int32_t char_count = 0;
    std::vector<gfx::Rect> bounding_rects;
    LinkTarget target;
  };

  // Represents an Image inside the page.
  struct Image {
    Image();
    Image(const Image& other);
    ~Image();

    // Index of the object in its page.
    int page_object_index;

    // Alt text is available only for PDFs that are tagged for accessibility.
    std::string alt_text;
    gfx::Rect bounding_rect;
  };

  // Represents a highlight within the page.
  struct Highlight {
    Highlight();
    Highlight(const Highlight& other);
    ~Highlight();

    // Start index of underlying text range. -1 indicates invalid value.
    int32_t start_char_index = -1;
    // Number of characters encompassed by this highlight.
    int32_t char_count = 0;
    gfx::Rect bounding_rect;

    // Color of the highlight in ARGB. Alpha is stored in the first 8 MSBs. RGB
    // follows after it with each using 8 bytes.
    uint32_t color;

    // Text of the popup note associated with highlight.
    std::string note_text;
  };

  // Represents a graphic containing both graphical primitives and text.
  struct Graphic {
    int32_t start_char_index = -1;
    int32_t char_count = 0;

    // The bounding rect of the graphic in screen coordinates.
    gfx::Rect bounding_rect;
  };

  // Returns a link index if the given character index is over a link, or -1
  // otherwise.
  int GetLink(int char_index, LinkTarget* target);
  // Calculate the locations of any links on the page.
  void CalculateLinks();
  // Populates weblinks on the page.
  void PopulateWebLinks();
  // Populates annotation links on the page.
  void PopulateAnnotationLinks();
  // Calculate the locations of images on the page.
  void CalculateImages();
  // Calculate the locations and character ranges of graphics on the page.
  void CalculateGraphics();
  // Calculates and caches the transform from page coordinates to pixels.
  void CalculatePageToPixelTransform();
  // Converts `page_rect` from page coordinates to page pixels. Rounds to whole
  // points unless `kPdfExactPageToPixelTransform` is enabled.
  gfx::RectF PageRectToPixelRect(const gfx::RectF& page_rect);
  // Returns the straight line segments on the page.
  std::vector<AccessibilityLineSegment> CalculateLineSegments();
  // Returns the filled axis-aligned rectangles on the page.
  std::vector<gfx::RectF> CalculateFilledRects();
  // Populate annotations like highlight and text field on the page.
  void PopulateAnnotations();
  // Populate `highlights_` with `annot`.
  void PopulateHighlight(FPDF_ANNOTATION annot);
  // Returns link type and fills target associated with a destination. Returns
  // NONSELECTABLE_AREA if detection failed.
  Area GetDestinationTarget(FPDF_DEST destination, LinkTarget* target);
  // Returns link type and fills target associated with a URI action. Returns
  // NONSELECTABLE_AREA if detection failed.
  Area GetURITarget(FPDF_ACTION uri_action, LinkTarget* target) const;
  // Calculates the set of character indices on which text runs need to be
  // broken for page objects such as links and images.
  void CalculatePageObjectTextRunBreaks();
  // Calculate and caches all text runs and character information on the page.
  void CalculateTextRuns();
  // Calculates and return a text run that starts exactly at `start_char_index`.
  AccessibilityTextRunInfo CalculateTextRunInfoAt(uint32_t start_char_index,
                                                  uint32_t chars_count);

  // Traverses the entire struct tree of the page recursively and extracts the
  // alt text from struct tree elements corresponding to the marked content IDs
  // present in `marked_content_id_to_images_map_`.
  void PopulateImageAltText();

  // Traverses a struct element and its sub-tree recursively and extracts the
  // alt text from struct elements corresponding to the marked content IDs
  // present in `marked_content_id_to_images_map_`. Uses `visited_elements` to
  // guard against malformed struct trees.
  void PopulateImageAltTextForStructElement(
      FPDF_STRUCTELEMENT current_element,
      std::set<FPDF_STRUCTELEMENT>& visited_elements);

  // Looks up marked content IDs from the structure element and associates the
  // corresponding text runs and images with the provided tree node.
  void AssociateMarkedContentWithStructureElement(
      FPDF_STRUCTELEMENT element,
      AccessibilityStructureElement* tree_node);

  // Traverses a structure element and its subtree recursively and extracts all
  // information, storing it in a corresponding hierarchy of
  // `AccessibilityStructureElement`s. Also, extracts the text run type or the
  // alt text from structure elements corresponding to the marked content IDs
  // present in `marked_content_id_to_text_runs_map_` or
  // `marked_content_id_to_images_map_` respectively. Uses `visited_elements` to
  // guard against malformed structure trees.
  std::unique_ptr<AccessibilityStructureElement> GetStructureSubtree(
      FPDF_STRUCTELEMENT element,
      std::set<FPDF_STRUCTELEMENT>& visited_elements);

  // Generates and sends the thumbnail using `send_callback`.
  void GenerateAndSendThumbnail(float device_pixel_ratio,
                                SendThumbnailCallback send_callback);

  raw_ptr<PDFiumEngine> const engine_;
  ScopedFPDFPage page_;
  ScopedFPDFTextPage text_page_;
  uint32_t index_;
  int preventing_page_unload_count_ = 0;
  int preventing_text_page_unload_count_ = 0;
  gfx::Rect rect_;
  bool calculated_text_runs_ = false;
  // Text runs are sorted by character index.
  std::vector<AccessibilityTextRunInfo> text_runs_;
  MarkedContentIdToTextRunInfoMap marked_content_id_to_text_runs_map_;
  // Track which text run indices have been associated with a structured node in
  // order to discover which text runs are unassociated with structured
  // elements. This information is used to determine how to interleave
  // structured and unstructured content in the final AXTree.
  std::set<size_t> associated_text_run_indices_;
  bool calculated_links_ = false;
  std::vector<Link> links_;
  bool calculated_images_ = false;
  MarkedContentIdToImageMap marked_content_id_to_images_map_;
  std::vector<Image> images_;
  bool calculated_graphics_ = false;
  std::vector<Graphic> graphics_;
  // Null until calculated, since a page may have no line segments.
  std::optional<std::vector<AccessibilityLineSegment>> line_segments_;
  // Null until calculated, since a page may have no filled rectangles.
  std::optional<std::vector<gfx::RectF>> filled_rects_;
  AccessibilitySegmentLimitsExceeded segment_limits_exceeded_;
  // Maps page coordinates to pixels without rounding to whole points. Null
  // until calculated, or if the page can't provide it.
  std::optional<gfx::Transform> page_to_pixel_transform_;
  bool calculated_annotations_ = false;
  std::vector<Highlight> highlights_;
  bool calculated_page_object_text_run_breaks_ = false;
  // The set of character indices on which text runs need to be broken for page
  // objects.
  std::set<int> page_object_text_run_breaks_;
  base::OnceClosure thumbnail_callback_;
  bool available_ = false;
  bool is_unloading_ = false;

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  // Indicates whether Searchify added text to this page or not. Note that if
  // this page has never been Searchified, then this is null.
  std::optional<bool> has_searchify_added_text_;
#endif

  base::WeakPtrFactory<PDFiumPage> weak_factory_{this};
};

constexpr uint32_t MakeARGB(unsigned int a,
                            unsigned int r,
                            unsigned int g,
                            unsigned int b) {
  return (a << 24) | (r << 16) | (g << 8) | b;
}

}  // namespace chrome_pdf

#endif  // PDF_PDFIUM_PDFIUM_PAGE_H_

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/clipboard_types.h"

#include <memory>
#include <optional>
#include <string>

#include "base/files/file_path.h"
#include "base/pickle.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "url/gurl.h"

namespace content {

namespace {

constexpr size_t kUtf16UnitSize = sizeof(std::u16string::value_type);

}  // namespace

TEST(ClipboardPasteDataTest, SizeOfEmptyData) {
  EXPECT_EQ(ClipboardPasteData().size(), 0u);
}

TEST(ClipboardPasteDataTest, SizeCountsUtf16FieldsInBytes) {
  ClipboardPasteData text;
  text.text = u"text";
  EXPECT_EQ(text.size(), 4 * kUtf16UnitSize);

  ClipboardPasteData html;
  html.html = u"<p>html</p>";
  EXPECT_EQ(html.size(), 11 * kUtf16UnitSize);

  ClipboardPasteData svg;
  svg.svg = u"<svg></svg>";
  EXPECT_EQ(svg.size(), 11 * kUtf16UnitSize);
}

TEST(ClipboardPasteDataTest, SizeCountsBinaryFieldsInBytes) {
  ClipboardPasteData rtf;
  rtf.rtf = "{\\rtf1}";
  EXPECT_EQ(rtf.size(), 7u);

  ClipboardPasteData png;
  png.png = {1, 2, 3};
  EXPECT_EQ(png.size(), 3u);

  ClipboardPasteData bitmap;
  bitmap.bitmap.allocN32Pixels(2, 3);
  EXPECT_EQ(bitmap.size(), bitmap.bitmap.computeByteSize());
  EXPECT_EQ(bitmap.size(), 2u * 3u * 4u);
}

TEST(ClipboardPasteDataTest, SizeCountsCustomDataTypesAndValues) {
  ClipboardPasteData data;
  data.custom_data[u"type"] = u"value";
  EXPECT_EQ(data.size(), (4 + 5) * kUtf16UnitSize);

  data.custom_data[u"other"] = u"";
  EXPECT_EQ(data.size(), (4 + 5 + 5) * kUtf16UnitSize);
}

// Pages control custom data types, so arbitrary data hidden in a type must
// count towards the size even if its value is tiny.
TEST(ClipboardPasteDataTest, SizeCountsLargeCustomDataType) {
  ClipboardPasteData data;
  data.custom_data[std::u16string(1000, u'x')] = u"A";
  EXPECT_EQ(data.size(), 1001 * kUtf16UnitSize);
}

TEST(ClipboardPasteDataTest, SizeIgnoresFilePaths) {
  ClipboardPasteData data;
  data.file_paths = {base::FilePath(FILE_PATH_LITERAL("/some/file"))};
  EXPECT_EQ(data.size(), 0u);
}

class ClipboardTypesEndpointTest : public RenderViewHostTestHarness {
 protected:
  static constexpr char kSourceUrl[] = "https://source.example.com/page";

  ClipboardTypesEndpointTest() { ui::TestClipboard::CreateForCurrentThread(); }

  ~ClipboardTypesEndpointTest() override {
    ui::Clipboard::DestroyClipboardForCurrentThread();
  }

  void SetUp() override {
    RenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL(kSourceUrl));
  }

  ClipboardEndpoint GetSourceEndpoint(
      ui::ClipboardBuffer buffer = ui::ClipboardBuffer::kCopyPaste) {
    base::test::TestFuture<ClipboardEndpoint> future;
    GetSourceClipboardEndpoint(/*data_dst=*/nullptr, buffer,
                               future.GetCallback());
    return future.Take();
  }

  // Copies text from `rfh`, as if its page was at `source_url`.
  void CopyFrom(RenderFrameHost& rfh, const GURL& source_url) {
    ui::ScopedClipboardWriter writer(
        ui::ClipboardBuffer::kCopyPaste,
        std::make_unique<ui::DataTransferEndpoint>(source_url));
    AddSourceDataToClipboardWriter(writer, rfh);
    writer.WriteText(u"copied text");
  }

  static std::optional<GURL> GetSourceUrl(const ClipboardEndpoint& endpoint) {
    if (!endpoint.data_transfer_endpoint() ||
        !endpoint.data_transfer_endpoint()->GetURL()) {
      return std::nullopt;
    }
    return *endpoint.data_transfer_endpoint()->GetURL();
  }
};

TEST_F(ClipboardTypesEndpointTest,
       SourceEndpointPreservesBrowserContextWhenSourceTabCloses) {
  const GURL source_url(kSourceUrl);
  CopyFrom(*main_rfh(), source_url);

  // While the source tab is alive, the endpoint resolves the frame and tab.
  ClipboardEndpoint live_endpoint = GetSourceEndpoint();
  EXPECT_EQ(live_endpoint.browser_context(), browser_context());
  EXPECT_EQ(live_endpoint.web_contents(), web_contents());
  EXPECT_EQ(live_endpoint.render_frame_host(), main_rfh());
  EXPECT_EQ(GetSourceUrl(live_endpoint), source_url);

  // Closing the source tab destroys the `RenderFrameHost` and `WebContents`,
  // but the live `BrowserContext` must still be preserved via
  // `ForUnloadedTab()`.
  DeleteContents();
  EXPECT_EQ(live_endpoint.render_frame_host(), nullptr);
  EXPECT_EQ(live_endpoint.web_contents(), nullptr);
  EXPECT_EQ(live_endpoint.browser_context(), browser_context());

  ClipboardEndpoint closed_tab_endpoint = GetSourceEndpoint();
  EXPECT_EQ(closed_tab_endpoint.browser_context(), browser_context());
  EXPECT_EQ(closed_tab_endpoint.web_contents(), nullptr);
  EXPECT_EQ(closed_tab_endpoint.render_frame_host(), nullptr);
  EXPECT_FALSE(closed_tab_endpoint.is_service_worker());
  EXPECT_EQ(GetSourceUrl(closed_tab_endpoint), source_url);
}

TEST_F(ClipboardTypesEndpointTest,
       SourceEndpointHandlesOffTheRecordAndDestroyedBrowserContext) {
  const GURL incognito_url("https://incognito.example.com/");
  auto otr_context = std::make_unique<TestBrowserContext>();
  otr_context->set_is_off_the_record(true);

  std::unique_ptr<WebContents> otr_contents =
      WebContents::Create(WebContents::CreateParams(otr_context.get()));
  // `CopyFrom()` writes a URL-only `DataTransferEndpoint` (without
  // `off_the_record`), matching platforms whose `GetSource()` does not carry
  // the OTR bit.
  CopyFrom(*otr_contents->GetPrimaryMainFrame(), incognito_url);

  // Close the source tab while `otr_context` is still alive.
  otr_contents.reset();

  ClipboardEndpoint unloaded_otr_endpoint = GetSourceEndpoint();
  EXPECT_EQ(unloaded_otr_endpoint.browser_context(), otr_context.get());
  EXPECT_EQ(unloaded_otr_endpoint.web_contents(), nullptr);
  EXPECT_EQ(unloaded_otr_endpoint.render_frame_host(), nullptr);
  ASSERT_TRUE(unloaded_otr_endpoint.data_transfer_endpoint().has_value());
  EXPECT_TRUE(unloaded_otr_endpoint.data_transfer_endpoint()->off_the_record());

  // Destroying the source `BrowserContext` must clear the fetcher result rather
  // than returning a dangling pointer, and subsequent lookups fall back to
  // `ForOutsideChrome()`.
  otr_context.reset();
  EXPECT_EQ(unloaded_otr_endpoint.browser_context(), nullptr);

  ClipboardEndpoint destroyed_context_endpoint = GetSourceEndpoint();
  EXPECT_EQ(destroyed_context_endpoint.browser_context(), nullptr);
  EXPECT_EQ(destroyed_context_endpoint.web_contents(), nullptr);
  EXPECT_EQ(destroyed_context_endpoint.render_frame_host(), nullptr);
}

// Token data that does not resolve to a live frame or `BrowserContext`, e.g.
// data written by another browser process or by a version that only wrote the
// frame token, is treated as coming from outside Chrome.
TEST_F(ClipboardTypesEndpointTest,
       UnknownSourceTokensFallBackToOutsideChromeEndpoint) {
  const GURL external_url("https://external.example.com/");
  GlobalRenderFrameHostToken unknown_rfh_token(42, blink::LocalFrameToken());

  auto write_tokens =
      [&](std::optional<base::UnguessableToken> browser_context_token) {
        base::Pickle pickle;
        pickle.WriteData(unknown_rfh_token.ToPickle().AsBytes());
        if (browser_context_token) {
          pickle.WriteUInt64(browser_context_token->GetHighForSerialization());
          pickle.WriteUInt64(browser_context_token->GetLowForSerialization());
        }
        ui::ScopedClipboardWriter writer(
            ui::ClipboardBuffer::kCopyPaste,
            std::make_unique<ui::DataTransferEndpoint>(external_url));
        writer.WritePickledData(pickle, SourceRFHTokenType());
        writer.WriteText(u"from another browser process");
      };

  for (const auto& browser_context_token :
       {std::optional<base::UnguessableToken>(),
        std::optional<base::UnguessableToken>(
            base::UnguessableToken::Create())}) {
    write_tokens(browser_context_token);
    ClipboardEndpoint endpoint = GetSourceEndpoint();
    EXPECT_EQ(endpoint.browser_context(), nullptr);
    EXPECT_EQ(GetSourceUrl(endpoint), external_url);
  }
}

// The token data is always read from the copy/paste buffer, so it must not
// attribute what is in another buffer to a closed tab.
TEST_F(ClipboardTypesEndpointTest, ClosedTabSourceOnlyForCopyPasteBuffer) {
  if (!ui::Clipboard::IsSupportedClipboardBuffer(
          ui::ClipboardBuffer::kSelection)) {
    GTEST_SKIP() << "No selection buffer on this platform.";
  }

  CopyFrom(*main_rfh(), GURL(kSourceUrl));
  DeleteContents();

  EXPECT_EQ(
      GetSourceEndpoint(ui::ClipboardBuffer::kSelection).browser_context(),
      nullptr);
  EXPECT_EQ(
      GetSourceEndpoint(ui::ClipboardBuffer::kCopyPaste).browser_context(),
      browser_context());
}

// The source frame can also go away because its tab navigated. Whether or not
// the old frame is still around, the data stays attributed to its
// `BrowserContext`.
TEST_F(ClipboardTypesEndpointTest, SourceKeepsBrowserContextAfterNavigation) {
  CopyFrom(*main_rfh(), GURL(kSourceUrl));

  NavigateAndCommit(GURL("https://other.example.com/"));

  EXPECT_EQ(GetSourceEndpoint().browser_context(), browser_context());
}

TEST_F(ClipboardTypesEndpointTest, IsClipboardOwnerMatchesSourceFrame) {
  CopyFrom(*main_rfh(), GURL(kSourceUrl));

  const ui::ClipboardSequenceNumberToken seqno =
      ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
          ui::ClipboardBuffer::kCopyPaste);

  base::test::TestFuture<bool> owner_future;
  main_rfh()->IsClipboardOwner(seqno, owner_future.GetCallback());
  EXPECT_TRUE(owner_future.Take());

  std::unique_ptr<WebContents> other_contents = CreateTestWebContents();
  base::test::TestFuture<bool> other_future;
  other_contents->GetPrimaryMainFrame()->IsClipboardOwner(
      seqno, other_future.GetCallback());
  EXPECT_FALSE(other_future.Take());
}

}  // namespace content

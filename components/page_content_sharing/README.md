# Page Content Sharing

Platform-agnostic core of the page content sharing framework, which will track,
from a single place in the browser, which tabs share their page content with AI
features. This component holds the `kPageContentSharing` feature flag and
`PageContentSharingService`, and must not depend on `//content` or `//ios/web`.
Embedder-specific code, such as `KeyedService` factories, tab bridges and UI,
lives in the embedder (e.g. `//chrome/browser/page_content_sharing`). Chrome on
iOS and Android are expected to reuse this core.

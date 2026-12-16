// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.feed.v2;

import com.google.protobuf.CodedOutputStream;

import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.UrlUtils;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.net.test.util.WebServer;

import java.io.IOException;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.util.Arrays;

/** A fake server which supplies Feedv2 content. */
public class TestFeedServer implements WebServer.RequestHandler {
    private static final String TAG = "TestFeedServer";
    private static final String FEED_RESPONSE_BINARYPB_PATH =
            "/chrome/test/data/android/feed/v2/feed_query_normal_response.binarypb";
    private final String mResponsePath;
    private WebServer mServer;
    private boolean mReceivedQueryRequest;

    /** Serves the default synthetic feed response. */
    public TestFeedServer(Profile profile) {
        this(profile, FEED_RESPONSE_BINARYPB_PATH);
    }

    /**
     * @param profile The profile whose prefs are overridden to point to this server.
     * @param responsePath Path, relative to the isolated test data root, of the serialized {@code
     *     feedwire.Response} to serve for feed queries.
     */
    public TestFeedServer(Profile profile, String responsePath) {
        mResponsePath = responsePath;
        try {
            mServer = new WebServer(0, false);
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        UserPrefs.get(profile).setString(Pref.HOST_OVERRIDE_HOST, getBaseUrl());
                        UserPrefs.get(profile)
                                .setString(Pref.DISCOVER_API_ENDPOINT_OVERRIDE, getBaseUrl());
                    });
            mServer.setRequestHandler(this);
        } catch (Exception e) {
            Log.e(TAG, "Unexpected exception", e);
        }
    }

    public void shutdown() {
        mServer.shutdown();
    }

    public String getBaseUrl() {
        return mServer.getBaseUrl();
    }

    @Override
    public void handleRequest(WebServer.HTTPRequest request, OutputStream output) {
        try {
            tryHandleRequest(request, output);
        } catch (IOException e) {
            Log.e(TAG, "Exception while handling request " + request, e);
        }
    }

    private void tryHandleRequest(WebServer.HTTPRequest request, OutputStream output)
            throws IOException {
        if (request.getMethod().equals("GET") && request.getURI().contains("/FeedQuery?")) {
            WebServer.writeResponse(output, WebServer.STATUS_OK, feedQueryResponse(mResponsePath));
            return;
        }
        if (request.getURI().contains("queryInteractiveFeed")) {
            WebServer.writeResponse(
                    output,
                    WebServer.STATUS_OK,
                    readFile(UrlUtils.getIsolatedTestFilePath(mResponsePath)));
            return;
        }

        // Note: Support could be added for NextPageQuery and actions:upload.
        Log.e(TAG, "Unhandled request: " + request);
    }

    private byte[] readFile(String filePath) throws IOException {
        RandomAccessFile file = new RandomAccessFile(filePath, "r");
        byte[] bytes = new byte[(int) file.length()];
        int bytesRead = file.read(bytes);
        file.close();
        if (bytesRead != bytes.length) {
            return Arrays.copyOfRange(bytes, 0, bytesRead);
        }
        return bytes;
    }

    private byte[] feedQueryResponse(String bodyFilePath) throws IOException {
        // Protos returned by the server have a varint header that encodes the size.
        byte[] encodedProtoResponse = readFile(UrlUtils.getIsolatedTestFilePath(bodyFilePath));
        byte[] fullResponse = new byte[encodedProtoResponse.length + 5];

        CodedOutputStream codedOutputStream = CodedOutputStream.newInstance(fullResponse);
        codedOutputStream.writeUInt32NoTag(encodedProtoResponse.length);
        codedOutputStream.writeRawBytes(encodedProtoResponse);
        codedOutputStream.flush();
        return Arrays.copyOfRange(fullResponse, 0, codedOutputStream.getTotalBytesWritten());
    }
}

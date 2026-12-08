// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import static java.nio.charset.StandardCharsets.UTF_8;

import com.sun.tools.javac.file.FSInfo;
import com.sun.tools.javac.file.JavacFileManager;
import com.sun.tools.javac.file.PathFileObject.CannotCreateUriError;
import com.sun.tools.javac.main.Option;
import com.sun.tools.javac.util.Context;

import java.io.BufferedOutputStream;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.Closeable;
import java.io.EOFException;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.io.Reader;
import java.io.Writer;
import java.net.URI; // nocheck
import java.net.URISyntaxException;
import java.nio.ByteBuffer;
import java.nio.CharBuffer;
import java.nio.channels.ClosedChannelException;
import java.nio.channels.FileChannel;
import java.nio.charset.CharsetDecoder;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.time.DateTimeException;
import java.time.LocalDateTime;
import java.time.ZoneId;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collection;
import java.util.Comparator;
import java.util.Iterator;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;
import java.util.TreeMap;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;
import java.util.regex.Pattern;
import java.util.zip.CRC32;
import java.util.zip.DataFormatException;
import java.util.zip.Inflater;
import java.util.zip.ZipEntry;
import java.util.zip.ZipException;
import java.util.zip.ZipOutputStream;

import javax.lang.model.SourceVersion;
import javax.lang.model.element.Modifier;
import javax.lang.model.element.NestingKind;
import javax.tools.FileObject;
import javax.tools.JavaFileObject;
import javax.tools.JavaFileObject.Kind;
import javax.tools.SimpleJavaFileObject;
import javax.tools.StandardLocation;

/**
 * A {@link JavacFileManager} subclass that lazily indexes {@link StandardLocation#CLASS_PATH} JAR
 * files directly from their raw ZIP central directories instead of opening every JAR through {@code
 * ZipFileSystem} and running {@code Files.walkFileTree}.
 *
 * <p>Directories, non-JAR entries, ZIP64/comment/stub/encrypted archives, and Multi-Release JARs
 * (when {@code --release} / {@code multi-release} is active) delegate cleanly to {@code super} on a
 * per-entry basis via synthetic {@link FallbackLocation}s while preserving exact classpath order.
 * Optionally intercepts {@link StandardLocation#CLASS_OUTPUT} to write {@code .class} outputs
 * directly into a hermetic {@code ZIP_STORED} JAR. All other locations delegate directly to {@code
 * super}.
 */
public class LazyJavacFileManager extends JavacFileManager {
    // ZIP record signatures (little-endian 32-bit values).
    private static final long LOCSIG = 0x04034b50L;
    private static final long CENSIG = 0x02014b50L;
    private static final long ENDSIG = 0x06054b50L;

    // ZIP header layout offsets and sizes.
    private static final int ENDHDR = 22;
    private static final int CENHDR = 46;
    private static final int LOCHDR = 30;
    private static final int ENDDSK = 4;
    private static final int ENDSTR = 6;
    private static final int ENDTOT = 10;
    private static final int ENDSIZ = 12;
    private static final int ENDOFF = 16;
    private static final int ENDCOM = 20;
    private static final int CENFLG = 8;
    private static final int CENHOW = 10;
    private static final int CENTIM = 12;
    private static final int CENSIZ = 20;
    private static final int CENLEN = 24;
    private static final int CENNAM = 28;
    private static final int CENEXT = 30;
    private static final int CENCOM = 32;
    private static final int CENOFF = 42;
    private static final int LOCNAM = 26;
    private static final int LOCEXT = 28;
    private static final int ZIP64_MAGICCOUNT = 0xFFFF;
    private static final long ZIP64_MAGICVAL = 0xFFFFFFFFL;

    // Leave 256 KiB headroom below Integer.MAX_VALUE so LOCHDR (30) + max LOCNAM (65535) +
    // max LOCEXT (65535) + LOCAL_HEADER_SLACK (128) + compSize can never overflow int, and
    // byte[] allocations never exceed VM array size limits (Integer.MAX_VALUE - 8).
    private static final long MAX_ENTRY_SIZE = Integer.MAX_VALUE - 0x40000;

    // Covers EOCD + entire CEN in one pread64 for >95% of Chromium interface JARs while keeping
    // scratch memory small.
    private static final int TAIL_READ_SIZE = 32 * 1024;
    // Extra bytes read speculatively with a local header so entries whose local extra field is
    // slightly larger than their CEN extra field still complete in a single pread64.
    private static final int LOCAL_HEADER_SLACK = 128;
    // Caps open read FileChannels to avoid Linux expand_fdtable() RCU stalls on large classpaths.
    private static final int CHANNEL_POOL_SIZE = 32;
    // Below 64 JARs, thread-spawn overhead outweighs parallel CEN scan gains.
    private static final int PARALLEL_SCAN_THRESHOLD = 64;
    // Cap worker threads so sharded/concurrent build actions do not oversubscribe the host.
    private static final int PARALLEL_SCAN_MAX_THREADS = 4;
    // Claim small chunks to amortize atomic contention while keeping load balanced across JARs.
    private static final int PARALLEL_SCAN_CHUNK_SIZE = 8;

    private static final byte[] META_INF_MANIFEST = "META-INF/MANIFEST.MF".getBytes(UTF_8);
    private static final byte[] META_INF_VERSIONS = "META-INF/versions/".getBytes(UTF_8);
    private static final byte[] DOT_CLASS = ".class".getBytes(UTF_8);
    private static final byte[] DOT_JAVA = ".java".getBytes(UTF_8);
    private static final byte[] DOT_HTML = ".html".getBytes(UTF_8);
    // Matches Chromium's zip_helpers._hermetic_date_time() (2001-01-01 00:00:00).
    private static final LocalDateTime HERMETIC_TIMESTAMP = LocalDateTime.of(2001, 1, 1, 0, 0);

    private final boolean mFastClassPath;
    private final Path mClassOutputJar;
    private final Map<String, byte[]> mOutputFiles;
    private final Object mInflaterLock = new Object();
    private final Set<String> mUsedClassPathJars = new LinkedHashSet<>();
    private FSInfo mCachedFsInfo;
    private ClassPathIndex mClassPathIndex;
    private Inflater mSharedInflater;

    public LazyJavacFileManager(Context context, boolean fastClassPath, Path classOutputJar) {
        super(context, /* register= */ true, null);
        mFastClassPath = fastClassPath;
        mClassOutputJar = classOutputJar;
        mOutputFiles = classOutputJar != null ? new ConcurrentHashMap<>() : null;
    }

    /** Decodes source bytes using javac's configured encoding and diagnostic reporting. */
    CharSequence decodeSourceBytes(JavaFileObject fo, byte[] bytes, boolean ignoreEncodingErrors) {
        CharBuffer cb = getCachedContent(fo);
        if (cb != null) {
            return cb;
        }
        ByteBuffer bb = ByteBuffer.wrap(bytes);
        JavaFileObject prev = log.useSource(fo);
        try {
            cb = decode(bb, ignoreEncodingErrors);
        } finally {
            log.useSource(prev);
        }
        if (!ignoreEncodingErrors) {
            cache(fo, cb);
        }
        return cb;
    }

    /** Opens a {@link Reader} using javac's configured encoding and error handling. */
    Reader openSourceReader(InputStream in, boolean ignoreEncodingErrors) {
        CharsetDecoder decoder = getDecoder(getEncodingName(), ignoreEncodingErrors);
        return new InputStreamReader(in, decoder);
    }

    /**
     * Writes in-memory {@code CLASS_OUTPUT} entries into {@link #mClassOutputJar} (and optionally
     * excluded entries into {@code filteredJar}) if {@link #mClassOutputJar} is set.
     *
     * <p>Glob lists are {@link File#pathSeparator}-delimited fnmatch patterns (where {@code *}
     * matches any characters including {@code /}).
     */
    void writeClassOutputJar(
            String includeGlobs, String excludeGlobs, Path filteredJar, String filteredExcludeGlobs)
            throws IOException {
        if (mClassOutputJar == null) {
            return;
        }
        Pattern includePattern = compileGlobs(includeGlobs);
        Pattern excludePattern = compileGlobs(excludeGlobs);
        Pattern filteredExcludePattern = compileGlobs(filteredExcludeGlobs);
        Map<String, byte[]> mainEntries = new TreeMap<>();
        Map<String, byte[]> filteredEntries = filteredJar != null ? new TreeMap<>() : null;
        for (Map.Entry<String, byte[]> entry : mOutputFiles.entrySet()) {
            String name = entry.getKey();
            boolean included =
                    (includePattern == null || includePattern.matcher(name).matches())
                            && (excludePattern == null || !excludePattern.matcher(name).matches());
            if (included) {
                mainEntries.put(name, entry.getValue());
            } else if (filteredEntries != null
                    && (filteredExcludePattern == null
                            || !filteredExcludePattern.matcher(name).matches())) {
                filteredEntries.put(name, entry.getValue());
            }
        }
        writeHermeticJar(mClassOutputJar, mainEntries);
        if (filteredJar != null) {
            writeHermeticJar(filteredJar, filteredEntries);
        }
    }

    private static void writeHermeticJar(Path jarPath, Map<String, byte[]> entries)
            throws IOException {
        Path parent = jarPath.getParent();
        if (parent != null) {
            Files.createDirectories(parent);
        }
        CRC32 crc = new CRC32();
        try (ZipOutputStream zos =
                new ZipOutputStream(
                        new BufferedOutputStream(Files.newOutputStream(jarPath), 65536))) {
            for (Map.Entry<String, byte[]> entry : entries.entrySet()) {
                byte[] data = entry.getValue();
                ZipEntry ze = new ZipEntry(entry.getKey());
                ze.setMethod(ZipEntry.STORED);
                ze.setSize(data.length);
                ze.setCompressedSize(data.length);
                crc.reset();
                crc.update(data);
                ze.setCrc(crc.getValue());
                ze.setTimeLocal(HERMETIC_TIMESTAMP);
                zos.putNextEntry(ze);
                zos.write(data);
                zos.closeEntry();
            }
        }
    }

    private static Pattern compileGlobs(String rawGlobs) {
        if (rawGlobs == null || rawGlobs.isEmpty()) {
            return null;
        }
        StringBuilder combined = new StringBuilder();
        for (String glob : rawGlobs.split(File.pathSeparator)) {
            if (glob.isEmpty()) {
                continue;
            }
            if (combined.length() > 0) {
                combined.append('|');
            }
            appendGlobRegex(combined, glob);
        }
        return combined.length() > 0 ? Pattern.compile(combined.toString(), Pattern.DOTALL) : null;
    }

    /** Translates a Python fnmatch-style glob (where {@code *} crosses {@code /}) into regex. */
    private static void appendGlobRegex(StringBuilder sb, String glob) {
        int i = 0;
        int n = glob.length();
        while (i < n) {
            char c = glob.charAt(i++);
            if (c == '*') {
                while (i < n && glob.charAt(i) == '*') {
                    i++;
                }
                sb.append(".*");
            } else if (c == '?') {
                sb.append('.');
            } else if (c == '[') {
                int j = i;
                if (j < n && glob.charAt(j) == '!') {
                    j++;
                }
                if (j < n && glob.charAt(j) == ']') {
                    j++;
                }
                while (j < n && glob.charAt(j) != ']') {
                    j++;
                }
                if (j >= n) {
                    sb.append("\\[");
                } else {
                    sb.append('[');
                    if (glob.charAt(i) == '!') {
                        sb.append('^');
                        i++;
                    }
                    for (; i < j; i++) {
                        char sc = glob.charAt(i);
                        if (sc == '\\' || sc == '^' || sc == '[' || sc == ']' || sc == '&') {
                            sb.append('\\');
                        }
                        sb.append(sc);
                    }
                    sb.append(']');
                    i = j + 1;
                }
            } else {
                if ("\\^$.|+(){}".indexOf(c) >= 0) {
                    sb.append('\\');
                }
                sb.append(c);
            }
        }
    }

    @Override
    public void setContext(Context context) {
        super.setContext(context);
        mCachedFsInfo = FSInfo.instance(context);
        invalidateClassPathIndex();
    }

    private void invalidateClassPathIndex() {
        if (mClassPathIndex != null) {
            mClassPathIndex.collectUsedJars(mUsedClassPathJars);
            try {
                mClassPathIndex.close();
            } catch (IOException ignored) {
            }
            mClassPathIndex = null;
        }
    }

    /** Writes one line per classpath JAR actually used during compilation (when fast CP is on). */
    void writeUsedClassPathJars(Path outputPath) throws IOException {
        if (!mFastClassPath) {
            return;
        }
        if (mClassPathIndex != null) {
            mClassPathIndex.collectUsedJars(mUsedClassPathJars);
        }
        Files.write(outputPath, mUsedClassPathJars, UTF_8);
    }

    private ClassPathIndex getClassPathIndex() throws IOException {
        if (mClassPathIndex == null) {
            mClassPathIndex = new ClassPathIndex(getLocationAsPaths(StandardLocation.CLASS_PATH));
        }
        return mClassPathIndex;
    }

    private InputStream inflate(byte[] buf, int off, int len, int uncompSize) throws IOException {
        synchronized (mInflaterLock) {
            if (mSharedInflater == null) {
                mSharedInflater = new Inflater(/* nowrap= */ true);
            }
            mSharedInflater.reset();
            mSharedInflater.setInput(buf, off, len);
            byte[] out = new byte[Math.max(uncompSize, 1)];
            int total = 0;
            try {
                while (!mSharedInflater.finished()) {
                    if (total == out.length) {
                        if (out.length >= MAX_ENTRY_SIZE) {
                            throw new ZipException("Inflated entry exceeds max size");
                        }
                        int newCap =
                                (int) Math.min(MAX_ENTRY_SIZE, Math.max((long) out.length * 2, 64));
                        out = Arrays.copyOf(out, newCap);
                    }
                    int n = mSharedInflater.inflate(out, total, out.length - total);
                    if (n == 0) {
                        if (mSharedInflater.finished()) {
                            break;
                        }
                        throw new EOFException("Unexpected end of ZLIB input stream");
                    }
                    total += n;
                }
            } catch (DataFormatException e) {
                throw new ZipException(e.getMessage());
            }
            return new ByteArrayInputStream(out, 0, total);
        }
    }

    @Override
    public boolean handleOption(Option option, String value) {
        boolean ok = super.handleOption(option, value);
        if (option == Option.CLASS_PATH || option == Option.MULTIRELEASE) {
            invalidateClassPathIndex();
        }
        return ok;
    }

    @Override
    public void setLocation(Location location, Iterable<? extends File> path) throws IOException {
        super.setLocation(location, path);
        if (location == StandardLocation.CLASS_PATH) {
            invalidateClassPathIndex();
        }
    }

    @Override
    public void setLocationFromPaths(Location location, Collection<? extends Path> path)
            throws IOException {
        super.setLocationFromPaths(location, path);
        if (location == StandardLocation.CLASS_PATH) {
            invalidateClassPathIndex();
        }
    }

    @Override
    public boolean hasLocation(Location location) {
        if (location == StandardLocation.CLASS_OUTPUT && mClassOutputJar != null) {
            return true;
        }
        return super.hasLocation(location);
    }

    @Override
    public Iterable<? extends File> getLocation(Location location) {
        if (location == StandardLocation.CLASS_OUTPUT && mClassOutputJar != null) {
            return List.of(mClassOutputJar.toFile());
        }
        return super.getLocation(location);
    }

    @Override
    public Collection<? extends Path> getLocationAsPaths(Location location) {
        if (location == StandardLocation.CLASS_OUTPUT && mClassOutputJar != null) {
            return List.of(mClassOutputJar);
        }
        return super.getLocationAsPaths(location);
    }

    private static String classEntryName(String className, Kind kind) {
        Objects.requireNonNull(className);
        Objects.requireNonNull(kind);
        if (kind != Kind.SOURCE && kind != Kind.CLASS) {
            throw new IllegalArgumentException("Invalid kind: " + kind);
        }
        return className.replace('.', '/') + kind.extension;
    }

    private static String relativeEntryName(String packageName, String relativeName) {
        Objects.requireNonNull(packageName);
        if (!isRelativeUri(relativeName) || relativeName.endsWith("/")) {
            throw new IllegalArgumentException("Invalid relative name: " + relativeName);
        }
        return packageName.isEmpty()
                ? relativeName
                : packageName.replace('.', '/') + "/" + relativeName;
    }

    @Override
    public JavaFileObject getJavaFileForOutput(
            Location location, String className, Kind kind, FileObject sibling) throws IOException {
        if (location == StandardLocation.CLASS_OUTPUT && mClassOutputJar != null) {
            return new MemoryOutputFileObject(classEntryName(className, kind), kind, mOutputFiles);
        }
        return super.getJavaFileForOutput(location, className, kind, sibling);
    }

    @Override
    public FileObject getFileForOutput(
            Location location, String packageName, String relativeName, FileObject sibling)
            throws IOException {
        if (location == StandardLocation.CLASS_OUTPUT && mClassOutputJar != null) {
            return new MemoryOutputFileObject(
                    relativeEntryName(packageName, relativeName), Kind.OTHER, mOutputFiles);
        }
        return super.getFileForOutput(location, packageName, relativeName, sibling);
    }

    @Override
    public Iterable<JavaFileObject> list(
            Location location, String packageName, Set<Kind> kinds, boolean recurse)
            throws IOException {
        if (location == StandardLocation.CLASS_OUTPUT && mClassOutputJar != null) {
            Objects.requireNonNull(packageName);
            Objects.requireNonNull(kinds);
            return listMemoryOutputFiles(packageName, kinds, recurse);
        }
        if (!mFastClassPath || location != StandardLocation.CLASS_PATH) {
            return super.list(location, packageName, kinds, recurse);
        }
        Objects.requireNonNull(packageName);
        Objects.requireNonNull(kinds);
        return getClassPathIndex().list(packageName, kinds, recurse);
    }

    private Iterable<JavaFileObject> listMemoryOutputFiles(
            String packageName, Set<Kind> kinds, boolean recurse) {
        String prefix = packageName.isEmpty() ? "" : packageName.replace('.', '/') + "/";
        List<JavaFileObject> results = new ArrayList<>();
        for (String entryName : mOutputFiles.keySet()) {
            if (!entryName.startsWith(prefix)) {
                continue;
            }
            if (!recurse && entryName.indexOf('/', prefix.length()) >= 0) {
                continue;
            }
            Kind kind = getKind(entryName);
            if (kinds.contains(kind)) {
                results.add(new MemoryOutputFileObject(entryName, kind, mOutputFiles));
            }
        }
        return results;
    }

    @Override
    public String inferBinaryName(Location location, JavaFileObject file) {
        if (file instanceof LazyJarFileObject || file instanceof MemoryOutputFileObject) {
            Objects.requireNonNull(location);
            if (location.isModuleOrientedLocation()) {
                throw new IllegalArgumentException(
                        "location is module-oriented: " + location.getName());
            }
            if (getLocationAsPaths(location) == null) {
                return null;
            }
            return file instanceof LazyJarFileObject lfo
                    ? lfo.inferBinaryName()
                    : ((MemoryOutputFileObject) file).inferBinaryName();
        }
        return super.inferBinaryName(location, file);
    }

    @Override
    public boolean isSameFile(FileObject a, FileObject b) {
        Objects.requireNonNull(a);
        Objects.requireNonNull(b);
        if (a instanceof LazyJarFileObject && b instanceof LazyJarFileObject) {
            return a.equals(b);
        }
        if (a instanceof LazyJarFileObject
                || b instanceof LazyJarFileObject
                || a instanceof MemoryOutputFileObject
                || b instanceof MemoryOutputFileObject) {
            return a.toUri().equals(b.toUri());
        }
        return super.isSameFile(a, b);
    }

    @Override
    public boolean contains(Location location, FileObject fo) throws IOException {
        if (fo instanceof MemoryOutputFileObject) {
            Objects.requireNonNull(location);
            if (!hasLocation(location)) {
                return super.contains(location, getJavaFileObject(mClassOutputJar));
            }
            return location == StandardLocation.CLASS_OUTPUT;
        }
        if (fo instanceof LazyJarFileObject lfo) {
            Objects.requireNonNull(location);
            if (!hasLocation(location)) {
                // Delegate to super with a real PathFileObject to preserve exact unknown-location
                // IllegalArgumentException semantics vs unset standard locations.
                return super.contains(location, getJavaFileObject(lfo.mJar.mCanonicalPath));
            }
            if (location.isModuleOrientedLocation()) {
                for (Set<Location> modLocs : listLocationsForModules(location)) {
                    for (Location modLoc : modLocs) {
                        if (contains(modLoc, lfo)) {
                            return true;
                        }
                    }
                }
                return false;
            }
            Collection<? extends Path> paths = getLocationAsPaths(location);
            if (paths == null) {
                return false;
            }
            Path jarCanon = lfo.mJar.mCanonicalPath;
            for (Path p : paths) {
                if (p.equals(lfo.mJar.mUserPath)
                        || mCachedFsInfo.getCanonicalFile(p).equals(jarCanon)) {
                    return true;
                }
            }
            return false;
        }
        return super.contains(location, fo);
    }

    @Override
    public JavaFileObject getJavaFileForInput(Location location, String className, Kind kind)
            throws IOException {
        if (location == StandardLocation.CLASS_OUTPUT && mClassOutputJar != null) {
            String entryName = classEntryName(className, kind);
            return mOutputFiles.containsKey(entryName)
                    ? new MemoryOutputFileObject(entryName, kind, mOutputFiles)
                    : null;
        }
        if (!mFastClassPath || location != StandardLocation.CLASS_PATH) {
            return super.getJavaFileForInput(location, className, kind);
        }
        Objects.requireNonNull(className);
        Objects.requireNonNull(kind);
        if (kind != Kind.SOURCE && kind != Kind.CLASS) {
            throw new IllegalArgumentException("Invalid kind: " + kind);
        }
        int lastDot = className.lastIndexOf('.');
        String pkgSlash = lastDot < 0 ? "" : className.substring(0, lastDot).replace('.', '/');
        String baseName =
                (lastDot < 0 ? className : className.substring(lastDot + 1)) + kind.extension;
        return (JavaFileObject)
                getClassPathIndex()
                        .getFile(
                                pkgSlash,
                                baseName,
                                fb -> super.getJavaFileForInput(fb, className, kind));
    }

    @Override
    public FileObject getFileForInput(Location location, String packageName, String relativeName)
            throws IOException {
        if (location == StandardLocation.CLASS_OUTPUT && mClassOutputJar != null) {
            String entryName = relativeEntryName(packageName, relativeName);
            return mOutputFiles.containsKey(entryName)
                    ? new MemoryOutputFileObject(entryName, Kind.OTHER, mOutputFiles)
                    : null;
        }
        if (!mFastClassPath || location != StandardLocation.CLASS_PATH) {
            return super.getFileForInput(location, packageName, relativeName);
        }
        String full = relativeEntryName(packageName, relativeName);
        int lastSlash = full.lastIndexOf('/');
        String pkgPath = lastSlash < 0 ? "" : full.substring(0, lastSlash);
        String baseName = lastSlash < 0 ? full : full.substring(lastSlash + 1);
        return getClassPathIndex()
                .getFile(
                        pkgPath,
                        baseName,
                        fb -> super.getFileForInput(fb, packageName, relativeName));
    }

    @Override
    public void flush() {
        invalidateClassPathIndex();
        super.flush();
    }

    @Override
    public void close() throws IOException {
        if (deferredCloseTimeout > 0) {
            super.close();
            return;
        }
        invalidateClassPathIndex();
        synchronized (mInflaterLock) {
            if (mSharedInflater != null) {
                mSharedInflater.end();
                mSharedInflater = null;
            }
        }
        super.close();
    }

    /** In-memory {@link JavaFileObject} capturing {@code CLASS_OUTPUT} bytes for a JAR. */
    private static final class MemoryOutputFileObject extends SimpleJavaFileObject {
        private final String mEntryName;
        private final Map<String, byte[]> mOutputFiles;

        MemoryOutputFileObject(String entryName, Kind kind, Map<String, byte[]> outputFiles) {
            super(createMemUri(entryName), kind);
            mEntryName = entryName;
            mOutputFiles = outputFiles;
        }

        private static URI createMemUri(String entryName) {
            try {
                return new URI("mem", "", "/" + entryName, null);
            } catch (URISyntaxException e) {
                throw new CannotCreateUriError(entryName, e);
            }
        }

        @Override
        public String getName() {
            return mEntryName;
        }

        @Override
        public OutputStream openOutputStream() {
            return new ByteArrayOutputStream(4096) {
                @Override
                public void close() {
                    mOutputFiles.put(mEntryName, toByteArray());
                }
            };
        }

        @Override
        public InputStream openInputStream() throws IOException {
            byte[] data = mOutputFiles.get(mEntryName);
            if (data == null) {
                throw new IOException("Output file not written: " + mEntryName);
            }
            return new ByteArrayInputStream(data);
        }

        @Override
        public boolean delete() {
            return mOutputFiles.remove(mEntryName) != null;
        }

        String inferBinaryName() {
            String ext = kind.extension;
            String withoutExt =
                    !ext.isEmpty() && mEntryName.endsWith(ext)
                            ? mEntryName.substring(0, mEntryName.length() - ext.length())
                            : mEntryName;
            return withoutExt.replace('/', '.');
        }
    }

    /**
     * Synthetic non-output location used to delegate a single fallback classpath entry to super.
     */
    private static final class FallbackLocation implements Location {
        final int mCpIndex;
        // Null for directories (only JAR/archive paths are reported in usage output).
        final Path mJarPath;
        volatile boolean mUsed;

        FallbackLocation(int cpIndex, Path jarPath) {
            mCpIndex = cpIndex;
            mJarPath = jarPath;
        }

        @Override
        public String getName() {
            return "LAZY_CP_FALLBACK_" + mCpIndex;
        }

        @Override
        public boolean isOutputLocation() {
            return false;
        }
    }

    @FunctionalInterface
    private interface FallbackLookup {
        FileObject lookup(FallbackLocation fb) throws IOException;
    }

    private record OrderedFileObject(int cpIndex, JavaFileObject fo) {}

    /**
     * Package-level index over all {@link StandardLocation#CLASS_PATH} paths.
     *
     * <p>Note: duplicate entry names within a single JAR are not deduplicated; standard JARs have
     * unique entries, keeping indexing linear with zero per-entry object allocation.
     */
    private final class ClassPathIndex implements Closeable {
        private final IndexedJar[] mJars;
        private final List<FallbackLocation> mFallbacks = new ArrayList<>();
        private final FileChannelPool mChannelPool = new FileChannelPool(CHANNEL_POOL_SIZE);
        private int mJarCount;

        // Open-addressing hash table mapping raw UTF-8 package bytes -> pkgId. Representative
        // bytes for pkgId are read from mPkgHead[pkgId] in mJars[mEntryJar[head]].mCenBytes.
        private int[] mPkgTable;
        private int mNumPkgs;
        private int[] mPkgRepLen;
        private int[] mPkgHash;
        private int[] mPkgHead;
        private int[] mPkgTail;

        // Parallel linked-list arrays of indexed entries across all IndexedJars.
        private int mNumEntries;
        private int[] mEntryJar;
        private int[] mEntryCen;
        private int[] mEntryNext;

        ClassPathIndex(Collection<? extends Path> paths) throws IOException {
            int n = paths == null ? 0 : paths.size();
            int pkgCap = 16;
            if (n > 0) {
                pkgCap = 64;
                while (pkgCap < n * 4) {
                    pkgCap <<= 1;
                }
            }
            mJars = new IndexedJar[n];
            mPkgTable = new int[pkgCap];
            Arrays.fill(mPkgTable, -1);
            int pkgArrCap = Math.max(pkgCap / 2, 16);
            mPkgRepLen = new int[pkgArrCap];
            mPkgHash = new int[pkgArrCap];
            mPkgHead = new int[pkgArrCap];
            mPkgTail = new int[pkgArrCap];
            int entryCap = n == 0 ? 0 : Math.max(n * 32, 64);
            mEntryJar = new int[entryCap];
            mEntryCen = new int[entryCap];
            mEntryNext = new int[entryCap];
            if (n == 0) {
                return;
            }
            buildIndex(paths.toArray(new Path[0]), multiReleaseValue != null);
        }

        private void buildIndex(Path[] pathArr, boolean checkMultiRelease) throws IOException {
            int n = pathArr.length;
            IndexedJar[] scannedJars = new IndexedJar[n];
            int[][] scannedCens = new int[n][];
            AtomicInteger nextIdx = new AtomicInteger();
            AtomicReference<Throwable> workerError = new AtomicReference<>();

            Runnable worker =
                    () -> {
                        try {
                            byte[] scratch = new byte[TAIL_READ_SIZE];
                            int[] jarCens = new int[256];
                            for (; ; ) {
                                int start = nextIdx.getAndAdd(PARALLEL_SCAN_CHUNK_SIZE);
                                if (start >= n) {
                                    break;
                                }
                                int end = Math.min(start + PARALLEL_SCAN_CHUNK_SIZE, n);
                                for (int i = start; i < end; i++) {
                                    Path path = pathArr[i];
                                    if (!isArchiveName(path)) {
                                        continue;
                                    }
                                    IndexedJar jar =
                                            IndexedJar.tryOpen(i, path, scratch, mChannelPool);
                                    if (jar == null) {
                                        continue;
                                    }
                                    int maxEntries = jar.mCenBytes.length / CENHDR;
                                    if (jarCens.length < maxEntries) {
                                        jarCens = new int[Math.max(jarCens.length * 2, maxEntries)];
                                    }
                                    int count = jar.collectEntries(checkMultiRelease, jarCens);
                                    if (count >= 0) {
                                        scannedJars[i] = jar;
                                        scannedCens[i] = Arrays.copyOf(jarCens, count);
                                    }
                                }
                            }
                        } catch (RuntimeException | Error e) {
                            workerError.compareAndSet(null, e);
                            nextIdx.set(n);
                        }
                    };

            int numWorkers =
                    n >= PARALLEL_SCAN_THRESHOLD
                            ? Math.min(
                                    PARALLEL_SCAN_MAX_THREADS,
                                    Runtime.getRuntime().availableProcessors())
                            : 1;
            Thread[] threads = new Thread[numWorkers - 1];
            try {
                for (int t = 0; t < threads.length; t++) {
                    Thread thread = new Thread(worker, "javac-cen-scan-" + t);
                    threads[t] = thread;
                    thread.start();
                }
                worker.run();
            } finally {
                nextIdx.set(n);
                boolean interrupted = false;
                for (Thread t : threads) {
                    if (t == null) {
                        continue;
                    }
                    while (true) {
                        try {
                            t.join();
                            break;
                        } catch (InterruptedException e) {
                            interrupted = true;
                        }
                    }
                }
                if (interrupted) {
                    Thread.currentThread().interrupt();
                }
            }
            Throwable err = workerError.get();
            if (err instanceof Error e) {
                throw e;
            }
            if (err instanceof RuntimeException e) {
                throw e;
            }

            for (int i = 0; i < n; i++) {
                IndexedJar jar = scannedJars[i];
                if (jar != null) {
                    jar.mCanonicalPath = mCachedFsInfo.getCanonicalFile(jar.mUserPath);
                    int jarIdx = mJarCount++;
                    mJars[jarIdx] = jar;
                    addJarEntries(jarIdx, jar.mCenBytes, scannedCens[i]);
                } else {
                    Path path = pathArr[i];
                    if (!mCachedFsInfo.exists(path)) {
                        continue;
                    }
                    boolean isDir = mCachedFsInfo.isDirectory(path);
                    // Delegate directories, multi-release JARs, ZIP64/comment/stub/corrupt
                    // archives, non-JAR archives, etc. to stock JavacFileManager.
                    FallbackLocation fb = new FallbackLocation(i, isDir ? null : path);
                    LazyJavacFileManager.super.setLocationFromPaths(fb, List.of(path));
                    mFallbacks.add(fb);
                }
            }
        }

        private static boolean isArchiveName(Path path) {
            Path fileNamePath = path.getFileName();
            if (fileNamePath == null) {
                return false;
            }
            String fileName = fileNamePath.toString();
            return fileName.endsWith(".jar") || fileName.endsWith(".zip");
        }

        private void addJarEntries(int jarIdx, byte[] cen, int[] cens) {
            int prevPkgOff = -1;
            int prevPkgLen = -1;
            int prevPkgId = -2; // -2: none, -1: invalid package
            for (int c : cens) {
                int nameOff = c + CENHDR;
                int nameLen = u2(cen, c + CENNAM);
                int lastSlash = lastIndexOf(cen, nameOff, nameOff + nameLen, (byte) '/');
                int pkgLen = lastSlash < 0 ? 0 : lastSlash - nameOff;
                int pkgId;
                if (prevPkgId != -2
                        && pkgLen == prevPkgLen
                        && (pkgLen == 0
                                || Arrays.equals(
                                        cen,
                                        nameOff,
                                        nameOff + pkgLen,
                                        cen,
                                        prevPkgOff,
                                        prevPkgOff + prevPkgLen))) {
                    pkgId = prevPkgId;
                } else {
                    if (pkgLen > 0 && !isValidPackage(cen, nameOff, pkgLen)) {
                        pkgId = -1;
                    } else {
                        pkgId = internPackage(cen, nameOff, pkgLen);
                    }
                    prevPkgOff = nameOff;
                    prevPkgLen = pkgLen;
                    prevPkgId = pkgId;
                }
                if (pkgId >= 0) {
                    appendEntry(pkgId, jarIdx, c);
                }
            }
        }

        private void appendEntry(int pkgId, int jarIdx, int cenOffset) {
            int e = mNumEntries++;
            if (e >= mEntryJar.length) {
                int newCap = Math.max(mEntryJar.length * 2, 64);
                mEntryJar = Arrays.copyOf(mEntryJar, newCap);
                mEntryCen = Arrays.copyOf(mEntryCen, newCap);
                mEntryNext = Arrays.copyOf(mEntryNext, newCap);
            }
            mEntryJar[e] = jarIdx;
            mEntryCen[e] = cenOffset;
            mEntryNext[e] = -1;
            int tail = mPkgTail[pkgId];
            if (tail == -1) {
                mPkgHead[pkgId] = e;
            } else {
                mEntryNext[tail] = e;
            }
            mPkgTail[pkgId] = e;
        }

        private int findPkgSlot(byte[] bytes, int off, int len, int hash) {
            int mask = mPkgTable.length - 1;
            int slot = hash & mask;
            while (true) {
                int id = mPkgTable[slot];
                if (id == -1) {
                    return slot;
                }
                if (mPkgHash[id] == hash && mPkgRepLen[id] == len) {
                    int head = mPkgHead[id];
                    byte[] rep = mJars[mEntryJar[head]].mCenBytes;
                    int repOff = mEntryCen[head] + CENHDR;
                    if (Arrays.equals(rep, repOff, repOff + len, bytes, off, off + len)) {
                        return slot;
                    }
                }
                slot = (slot + 1) & mask;
            }
        }

        private int internPackage(byte[] cen, int off, int len) {
            int hash = hashBytes(cen, off, len);
            int slot = findPkgSlot(cen, off, len, hash);
            int existing = mPkgTable[slot];
            if (existing != -1) {
                return existing;
            }
            if ((mNumPkgs + 1) * 3 > mPkgTable.length * 2) {
                rehashPackages();
                slot = findPkgSlot(cen, off, len, hash);
            }
            int newId = mNumPkgs++;
            if (newId >= mPkgRepLen.length) {
                int newCap = mPkgRepLen.length * 2;
                mPkgRepLen = Arrays.copyOf(mPkgRepLen, newCap);
                mPkgHash = Arrays.copyOf(mPkgHash, newCap);
                mPkgHead = Arrays.copyOf(mPkgHead, newCap);
                mPkgTail = Arrays.copyOf(mPkgTail, newCap);
            }
            mPkgRepLen[newId] = len;
            mPkgHash[newId] = hash;
            mPkgHead[newId] = -1;
            mPkgTail[newId] = -1;
            mPkgTable[slot] = newId;
            return newId;
        }

        private void rehashPackages() {
            int newCap = mPkgTable.length * 2;
            int[] newTable = new int[newCap];
            Arrays.fill(newTable, -1);
            int mask = newCap - 1;
            for (int id = 0; id < mNumPkgs; id++) {
                int slot = mPkgHash[id] & mask;
                while (newTable[slot] != -1) {
                    slot = (slot + 1) & mask;
                }
                newTable[slot] = id;
            }
            mPkgTable = newTable;
        }

        private int findPackage(byte[] bytes) {
            return mPkgTable[
                    findPkgSlot(bytes, 0, bytes.length, hashBytes(bytes, 0, bytes.length))];
        }

        Iterable<JavaFileObject> list(String packageName, Set<Kind> kinds, boolean recurse)
                throws IOException {
            if (recurse) {
                return listRecursive(packageName, kinds);
            }
            byte[] pkgBytes = packageName.replace('.', '/').getBytes(UTF_8);
            int pkgId = findPackage(pkgBytes);
            int e = pkgId >= 0 ? mPkgHead[pkgId] : -1;
            if (e == -1 && mFallbacks.isEmpty()) {
                return List.of();
            }
            List<JavaFileObject> result = new ArrayList<>();
            int fbIdx = 0;
            int fbCount = mFallbacks.size();
            while (e != -1 || fbIdx < fbCount) {
                if (fbIdx < fbCount
                        && (e == -1
                                || mFallbacks.get(fbIdx).mCpIndex < mJars[mEntryJar[e]].mCpIndex)) {
                    FallbackLocation fb = mFallbacks.get(fbIdx++);
                    for (JavaFileObject fo :
                            LazyJavacFileManager.super.list(
                                    fb, packageName, kinds, /* recurse= */ false)) {
                        fb.mUsed = true;
                        result.add(fo);
                    }
                    continue;
                }
                IndexedJar jar = mJars[mEntryJar[e]];
                int cenOff = mEntryCen[e];
                Kind kind =
                        kindOfEntry(
                                jar.mCenBytes, cenOff + CENHDR, u2(jar.mCenBytes, cenOff + CENNAM));
                if (kinds.contains(kind)) {
                    result.add(new LazyJarFileObject(jar, cenOff, kind));
                }
                e = mEntryNext[e];
            }
            return result;
        }

        private Iterable<JavaFileObject> listRecursive(String packageName, Set<Kind> kinds)
                throws IOException {
            byte[] prefix = packageName.replace('.', '/').getBytes(UTF_8);
            // Collect (cpIndex, JavaFileObject) pairs and preserve classpath order.
            List<OrderedFileObject> ordered = new ArrayList<>();
            for (int id = 0; id < mNumPkgs; id++) {
                int head = mPkgHead[id];
                byte[] rep = mJars[mEntryJar[head]].mCenBytes;
                int off = mEntryCen[head] + CENHDR;
                int len = mPkgRepLen[id];
                if (prefix.length > 0
                        && (len < prefix.length
                                || (len > prefix.length && rep[off + prefix.length] != '/')
                                || !Arrays.equals(
                                        rep, off, off + prefix.length, prefix, 0, prefix.length))) {
                    continue;
                }
                for (int e = head; e != -1; e = mEntryNext[e]) {
                    IndexedJar jar = mJars[mEntryJar[e]];
                    int cenOff = mEntryCen[e];
                    Kind kind =
                            kindOfEntry(
                                    jar.mCenBytes,
                                    cenOff + CENHDR,
                                    u2(jar.mCenBytes, cenOff + CENNAM));
                    if (kinds.contains(kind)) {
                        ordered.add(
                                new OrderedFileObject(
                                        jar.mCpIndex, new LazyJarFileObject(jar, cenOff, kind)));
                    }
                }
            }
            for (FallbackLocation fb : mFallbacks) {
                for (JavaFileObject fo :
                        LazyJavacFileManager.super.list(
                                fb, packageName, kinds, /* recurse= */ true)) {
                    fb.mUsed = true;
                    ordered.add(new OrderedFileObject(fb.mCpIndex, fo));
                }
            }
            ordered.sort(Comparator.comparingInt(a -> a.cpIndex));
            List<JavaFileObject> result = new ArrayList<>(ordered.size());
            for (OrderedFileObject o : ordered) {
                result.add(o.fo);
            }
            return result;
        }

        FileObject getFile(String pkgSlash, String baseName, FallbackLookup fallbackLookup)
                throws IOException {
            byte[] pkgBytes = pkgSlash.getBytes(UTF_8);
            byte[] baseBytes = baseName.getBytes(UTF_8);
            int pkgId = findPackage(pkgBytes);
            int e = pkgId >= 0 ? mPkgHead[pkgId] : -1;
            int fbIdx = 0;
            int fbCount = mFallbacks.size();
            while (e != -1 || fbIdx < fbCount) {
                if (fbIdx < fbCount
                        && (e == -1
                                || mFallbacks.get(fbIdx).mCpIndex < mJars[mEntryJar[e]].mCpIndex)) {
                    FallbackLocation fb = mFallbacks.get(fbIdx++);
                    FileObject fo = fallbackLookup.lookup(fb);
                    if (fo != null) {
                        fb.mUsed = true;
                        return fo;
                    }
                    continue;
                }
                IndexedJar jar = mJars[mEntryJar[e]];
                int cenOff = mEntryCen[e];
                int nameOff = cenOff + CENHDR;
                int nameLen = u2(jar.mCenBytes, cenOff + CENNAM);
                int baseStart = pkgBytes.length == 0 ? nameOff : nameOff + pkgBytes.length + 1;
                if (nameOff + nameLen - baseStart == baseBytes.length
                        && Arrays.equals(
                                jar.mCenBytes,
                                baseStart,
                                nameOff + nameLen,
                                baseBytes,
                                0,
                                baseBytes.length)) {
                    Kind kind = kindOfEntry(jar.mCenBytes, nameOff, nameLen);
                    return new LazyJarFileObject(jar, cenOff, kind);
                }
                e = mEntryNext[e];
            }
            return null;
        }

        void collectUsedJars(Set<String> out) {
            for (int i = 0; i < mJarCount; i++) {
                if (mJars[i].mUsed) {
                    out.add(mJars[i].mUserPath.toString());
                }
            }
            for (FallbackLocation fb : mFallbacks) {
                if (fb.mUsed && fb.mJarPath != null) {
                    out.add(fb.mJarPath.toString());
                }
            }
        }

        @Override
        public void close() throws IOException {
            mChannelPool.close();
            for (FallbackLocation fb : mFallbacks) {
                try {
                    LazyJavacFileManager.super.setLocationFromPaths(fb, List.of());
                } catch (IOException ignored) {
                }
            }
        }
    }

    /**
     * Reference-counted LRU pool of read-only {@link FileChannel}s keyed by canonical JAR path.
     * Caps open file descriptors while avoiding closing a channel mid-read on eviction or {@link
     * #close()}.
     */
    private static final class FileChannelPool implements Closeable {
        private static final class Entry {
            final FileChannel mChannel;
            int mRefCount;
            boolean mEvicted;

            Entry(FileChannel channel) {
                mChannel = channel;
            }
        }

        private final int mMaxSize;
        private final LinkedHashMap<Path, Entry> mCache;
        private boolean mClosed;

        FileChannelPool(int maxSize) {
            mMaxSize = maxSize;
            mCache = new LinkedHashMap<>(maxSize * 2, 0.75f, /* accessOrder= */ true);
        }

        Entry acquire(Path path) throws IOException {
            Entry result;
            Entry toClose = null;
            synchronized (this) {
                if (mClosed) {
                    throw new ClosedChannelException();
                }
                result = mCache.get(path);
                if (result != null) {
                    if (result.mChannel.isOpen()) {
                        result.mRefCount++;
                        return result;
                    }
                    mCache.remove(path);
                    result.mEvicted = true;
                }
                result = new Entry(FileChannel.open(path, StandardOpenOption.READ));
                result.mRefCount = 1;
                mCache.put(path, result);
                if (mCache.size() > mMaxSize) {
                    Iterator<Entry> it = mCache.values().iterator();
                    Entry eldest = it.next();
                    it.remove();
                    eldest.mEvicted = true;
                    if (eldest.mRefCount == 0) {
                        toClose = eldest;
                    }
                }
            }
            if (toClose != null) {
                closeQuietly(toClose.mChannel);
            }
            return result;
        }

        void release(Entry entry) {
            boolean shouldClose;
            synchronized (this) {
                entry.mRefCount--;
                shouldClose = entry.mEvicted && entry.mRefCount == 0;
            }
            if (shouldClose) {
                closeQuietly(entry.mChannel);
            }
        }

        @Override
        public void close() {
            List<Entry> toClose = new ArrayList<>();
            synchronized (this) {
                if (mClosed) {
                    return;
                }
                mClosed = true;
                for (Entry entry : mCache.values()) {
                    entry.mEvicted = true;
                    if (entry.mRefCount == 0) {
                        toClose.add(entry);
                    }
                }
                mCache.clear();
            }
            for (Entry entry : toClose) {
                closeQuietly(entry.mChannel);
            }
        }

        private static void closeQuietly(FileChannel ch) {
            try {
                ch.close();
            } catch (IOException ignored) {
            }
        }
    }

    /**
     * A JAR whose raw central directory has been read into memory; reads lease a {@link
     * FileChannel} on demand from {@link FileChannelPool}.
     */
    private static final class IndexedJar {
        final int mCpIndex;
        final Path mUserPath;
        Path mCanonicalPath;
        final byte[] mCenBytes;
        private final long mFileSize;
        private final FileChannelPool mPool;
        private String mAbsUri;
        volatile boolean mUsed;

        private IndexedJar(
                int cpIndex, Path userPath, byte[] cenBytes, long fileSize, FileChannelPool pool) {
            mCpIndex = cpIndex;
            mUserPath = userPath;
            mCenBytes = cenBytes;
            mFileSize = fileSize;
            mPool = pool;
        }

        static IndexedJar tryOpen(
                int cpIndex, Path userPath, byte[] scratch, FileChannelPool pool) {
            try (FileChannel ch = FileChannel.open(userPath, StandardOpenOption.READ)) {
                long size = ch.size();
                if (size < ENDHDR) {
                    return null;
                }
                int tailLen = (int) Math.min(size, scratch.length);
                long tailStart = size - tailLen;
                if (!readFully(ch, tailStart, scratch, 0, tailLen)) {
                    return null;
                }
                int eocdIdx = tailLen - ENDHDR;
                // Require an uncommented, single-disk EOCD directly at EOF; archives with ZIP
                // comments, multi-disk metadata, ZIP64, or prepended stubs fall back to super.
                if (u4(scratch, eocdIdx) != ENDSIG
                        || u2(scratch, eocdIdx + ENDCOM) != 0
                        || u2(scratch, eocdIdx + ENDDSK) != 0
                        || u2(scratch, eocdIdx + ENDSTR) != 0) {
                    return null;
                }
                int totalEntries = u2(scratch, eocdIdx + ENDTOT);
                long cdSize = u4(scratch, eocdIdx + ENDSIZ);
                long cdOffset = u4(scratch, eocdIdx + ENDOFF);
                if (totalEntries == ZIP64_MAGICCOUNT
                        || cdSize == ZIP64_MAGICVAL
                        || cdOffset == ZIP64_MAGICVAL) {
                    return null;
                }
                long eocdFileOff = tailStart + eocdIdx;
                if (cdSize > MAX_ENTRY_SIZE || cdOffset + cdSize != eocdFileOff) {
                    return null;
                }
                int cdSizeInt = (int) cdSize;
                byte[] cenBytes;
                if (cdOffset >= tailStart) {
                    int rel = (int) (cdOffset - tailStart);
                    cenBytes = Arrays.copyOfRange(scratch, rel, rel + cdSizeInt);
                } else {
                    cenBytes = new byte[cdSizeInt];
                    if (!readFully(ch, cdOffset, cenBytes, 0, cdSizeInt)) {
                        return null;
                    }
                }
                return new IndexedJar(cpIndex, userPath, cenBytes, size, pool);
            } catch (IOException e) {
                return null;
            }
        }

        /**
         * Validates all CEN entries and writes non-directory entry offsets into {@code outCens}
         * (which must be at least {@code mCenBytes.length / CENHDR} long). Returns entry count, or
         * {@code -1} if this JAR needs fallback (multi-release, ZIP64/oversize/encrypted entry,
         * non-normalized path, unsupported compression, or corrupt header).
         */
        int collectEntries(boolean checkMultiRelease, int[] outCens) {
            byte[] cen = mCenBytes;
            int limit = cen.length;
            int count = 0;
            boolean hasManifest = false;
            boolean hasVersions = false;
            for (int pos = 0; pos < limit; ) {
                if (limit - pos < CENHDR || u4(cen, pos) != CENSIG) {
                    return -1;
                }
                int flags = u2(cen, pos + CENFLG);
                int how = u2(cen, pos + CENHOW);
                int nameLen = u2(cen, pos + CENNAM);
                int extLen = u2(cen, pos + CENEXT);
                int comLen = u2(cen, pos + CENCOM);
                int nameOff = pos + CENHDR;
                if (limit - nameOff < nameLen + extLen + comLen) {
                    return -1;
                }
                int next = nameOff + nameLen + extLen + comLen;
                if (nameLen > 0 && cen[nameOff + nameLen - 1] != '/') {
                    if ((flags & 1) != 0
                            || (how != ZipEntry.STORED && how != ZipEntry.DEFLATED)
                            || cen[nameOff] == '/'
                            || containsDoubleSlash(cen, nameOff, nameLen)) {
                        return -1;
                    }
                    if (u4(cen, pos + CENOFF) == ZIP64_MAGICVAL
                            || u4(cen, pos + CENSIZ) > MAX_ENTRY_SIZE
                            || u4(cen, pos + CENLEN) > MAX_ENTRY_SIZE) {
                        return -1;
                    }
                    if (checkMultiRelease && cen[nameOff] == 'M') {
                        if (!hasManifest
                                && nameLen == META_INF_MANIFEST.length
                                && Arrays.equals(
                                        cen,
                                        nameOff,
                                        nameOff + META_INF_MANIFEST.length,
                                        META_INF_MANIFEST,
                                        0,
                                        META_INF_MANIFEST.length)) {
                            hasManifest = true;
                        } else if (!hasVersions
                                && nameLen > META_INF_VERSIONS.length
                                && Arrays.equals(
                                        cen,
                                        nameOff,
                                        nameOff + META_INF_VERSIONS.length,
                                        META_INF_VERSIONS,
                                        0,
                                        META_INF_VERSIONS.length)) {
                            hasVersions = true;
                        }
                        if (hasManifest && hasVersions) {
                            return -1;
                        }
                    }
                    outCens[count++] = pos;
                }
                pos = next;
            }
            return count;
        }

        String absUri() {
            if (mAbsUri == null) {
                mAbsUri = mCanonicalPath.toUri().toString();
            }
            return mAbsUri;
        }

        InputStream openEntry(int cenOffset, LazyJavacFileManager fm) throws IOException {
            mUsed = true;
            byte[] cen = mCenBytes;
            long locOff = u4(cen, cenOffset + CENOFF);
            int nameLen = u2(cen, cenOffset + CENNAM);
            int cenExtLen = u2(cen, cenOffset + CENEXT);
            int how = u2(cen, cenOffset + CENHOW);
            int compSize = (int) u4(cen, cenOffset + CENSIZ);
            int uncompSize = (int) u4(cen, cenOffset + CENLEN);

            if (locOff > mFileSize - LOCHDR) {
                throw new ZipException("Truncated local header in " + mUserPath);
            }
            int readLen =
                    (int)
                            Math.min(
                                    (long) LOCHDR
                                            + nameLen
                                            + cenExtLen
                                            + compSize
                                            + LOCAL_HEADER_SLACK,
                                    mFileSize - locOff);
            byte[] buf = new byte[readLen];
            int dataOff;
            FileChannelPool.Entry lease = mPool.acquire(mCanonicalPath);
            try {
                FileChannel ch = lease.mChannel;
                if (!readFully(ch, locOff, buf, 0, readLen)) {
                    throw new ZipException("Unexpected EOF in " + mUserPath);
                }
                if (u4(buf, 0) != LOCSIG) {
                    throw new ZipException("Invalid local header signature in " + mUserPath);
                }
                int locNameLen = u2(buf, LOCNAM);
                int locExtLen = u2(buf, LOCEXT);
                dataOff = LOCHDR + locNameLen + locExtLen;
                if ((long) dataOff + compSize > readLen) {
                    buf = new byte[compSize];
                    if (!readFully(ch, locOff + dataOff, buf, 0, compSize)) {
                        throw new ZipException("Unexpected EOF reading entry in " + mUserPath);
                    }
                    dataOff = 0;
                }
            } finally {
                mPool.release(lease);
            }
            if (how == ZipEntry.STORED) {
                return new ByteArrayInputStream(buf, dataOff, compSize);
            }
            return fm.inflate(buf, dataOff, compSize, uncompSize);
        }
    }

    /** Lightweight {@link JavaFileObject} backed directly by an {@link IndexedJar} CEN entry. */
    private final class LazyJarFileObject implements JavaFileObject {
        final IndexedJar mJar;
        private final int mCenOffset;
        private final Kind mKind;
        private String mEntryName;
        private String mBinaryName;

        LazyJarFileObject(IndexedJar jar, int cenOffset, Kind kind) {
            mJar = jar;
            mCenOffset = cenOffset;
            mKind = kind;
        }

        private String entryName() {
            if (mEntryName == null) {
                int nameOff = mCenOffset + CENHDR;
                int nameLen = u2(mJar.mCenBytes, mCenOffset + CENNAM);
                mEntryName = new String(mJar.mCenBytes, nameOff, nameLen, UTF_8);
            }
            return mEntryName;
        }

        String inferBinaryName() {
            if (mBinaryName == null) {
                int nameOff = mCenOffset + CENHDR;
                int nameLen = u2(mJar.mCenBytes, mCenOffset + CENNAM);
                int end;
                if (mKind != Kind.OTHER) {
                    end = nameOff + nameLen - mKind.extension.length();
                } else {
                    int dot = lastIndexOf(mJar.mCenBytes, nameOff, nameOff + nameLen, (byte) '.');
                    int slash = lastIndexOf(mJar.mCenBytes, nameOff, nameOff + nameLen, (byte) '/');
                    end = dot > slash ? dot : nameOff + nameLen;
                }
                mBinaryName =
                        new String(mJar.mCenBytes, nameOff, end - nameOff, UTF_8).replace('/', '.');
            }
            return mBinaryName;
        }

        @Override
        public Kind getKind() {
            return mKind;
        }

        @Override
        public boolean isNameCompatible(String simpleName, Kind k) {
            Objects.requireNonNull(simpleName);
            Objects.requireNonNull(k);
            if (k == Kind.OTHER && mKind != Kind.OTHER) {
                return false;
            }
            String en = entryName();
            int slash = en.lastIndexOf('/');
            String base = slash < 0 ? en : en.substring(slash + 1);
            return base.equals(simpleName + k.extension);
        }

        @Override
        public NestingKind getNestingKind() {
            return null;
        }

        @Override
        public Modifier getAccessLevel() {
            return null;
        }

        @Override
        public URI toUri() {
            try {
                String encodedPath = new URI(null, null, "/" + entryName(), null).getRawPath();
                return URI.create("jar:" + mJar.absUri() + "!" + encodedPath);
            } catch (URISyntaxException e) {
                throw new CannotCreateUriError(entryName(), e);
            }
        }

        @Override
        public String getName() {
            return mJar.mUserPath + "(/" + entryName() + ")";
        }

        @Override
        public InputStream openInputStream() throws IOException {
            return mJar.openEntry(mCenOffset, LazyJavacFileManager.this);
        }

        @Override
        public OutputStream openOutputStream() {
            throw new UnsupportedOperationException();
        }

        @Override
        public Reader openReader(boolean ignoreEncodingErrors) throws IOException {
            return openSourceReader(openInputStream(), ignoreEncodingErrors);
        }

        @Override
        public CharSequence getCharContent(boolean ignoreEncodingErrors) throws IOException {
            CharBuffer cb = getCachedContent(this);
            if (cb == null) {
                try (InputStream in = openInputStream()) {
                    ByteBuffer bb = makeByteBuffer(in);
                    JavaFileObject prev = log.useSource(this);
                    try {
                        cb = decode(bb, ignoreEncodingErrors);
                    } finally {
                        log.useSource(prev);
                    }
                    recycleByteBuffer(bb);
                    if (!ignoreEncodingErrors) {
                        cache(this, cb);
                    }
                }
            }
            return cb;
        }

        @Override
        public Writer openWriter() {
            throw new UnsupportedOperationException();
        }

        @Override
        public long getLastModified() {
            int dosTime = u2(mJar.mCenBytes, mCenOffset + CENTIM);
            int dosDate = u2(mJar.mCenBytes, mCenOffset + CENTIM + 2);
            return dosToEpochMillis(dosDate, dosTime);
        }

        @Override
        public boolean delete() {
            return false;
        }

        @Override
        public boolean equals(Object obj) {
            if (this == obj) {
                return true;
            }
            if (!(obj instanceof LazyJarFileObject other)) {
                return false;
            }
            return mCenOffset == other.mCenOffset
                    && mJar.mCanonicalPath.equals(other.mJar.mCanonicalPath);
        }

        @Override
        public int hashCode() {
            return 31 * mJar.mCanonicalPath.hashCode() + mCenOffset;
        }

        @Override
        public String toString() {
            return "LazyJarFileObject[" + mJar.mUserPath + ":/" + entryName() + "]";
        }
    }

    // --- Low-level byte & ZIP helpers ---

    private static boolean readFully(
            FileChannel ch, long fileOffset, byte[] dst, int dstOff, int len) throws IOException {
        ByteBuffer buf = ByteBuffer.wrap(dst, dstOff, len);
        long pos = fileOffset;
        while (buf.hasRemaining()) {
            int n = ch.read(buf, pos);
            if (n < 0) {
                return false;
            }
            pos += n;
        }
        return true;
    }

    private static int u2(byte[] b, int off) {
        return (b[off] & 0xFF) | ((b[off + 1] & 0xFF) << 8);
    }

    private static long u4(byte[] b, int off) {
        return ((long) (b[off] & 0xFF))
                | ((long) (b[off + 1] & 0xFF) << 8)
                | ((long) (b[off + 2] & 0xFF) << 16)
                | ((long) (b[off + 3] & 0xFF) << 24);
    }

    private static boolean containsDoubleSlash(byte[] b, int off, int len) {
        int end = off + len - 1;
        for (int i = off; i < end; i++) {
            if (b[i] == '/' && b[i + 1] == '/') {
                return true;
            }
        }
        return false;
    }

    private static int lastIndexOf(byte[] b, int from, int to, byte target) {
        for (int i = to - 1; i >= from; i--) {
            if (b[i] == target) {
                return i;
            }
        }
        return -1;
    }

    private static int hashBytes(byte[] b, int off, int len) {
        int h = 0;
        for (int i = 0; i < len; i++) {
            h = 31 * h + b[off + i];
        }
        return h;
    }

    private static boolean isValidPackage(byte[] b, int off, int len) {
        int end = off + len;
        boolean atStart = true;
        for (int i = off; i < end; i++) {
            byte c = b[i];
            if (c < 0) {
                // Non-ASCII UTF-8: fall back to SourceVersion.isIdentifier per segment.
                return isValidPackageSlow(new String(b, off, len, UTF_8));
            }
            if (c == '/') {
                if (atStart) {
                    return false;
                }
                atStart = true;
            } else if (atStart) {
                if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$')) {
                    return false;
                }
                atStart = false;
            } else {
                if (!((c >= 'a' && c <= 'z')
                        || (c >= 'A' && c <= 'Z')
                        || (c >= '0' && c <= '9')
                        || c == '_'
                        || c == '$')) {
                    return false;
                }
            }
        }
        return !atStart;
    }

    private static boolean isValidPackageSlow(String pkg) {
        int start = 0;
        while (true) {
            int slash = pkg.indexOf('/', start);
            String seg = slash < 0 ? pkg.substring(start) : pkg.substring(start, slash);
            if (seg.isEmpty() || !SourceVersion.isIdentifier(seg)) {
                return false;
            }
            if (slash < 0) {
                return true;
            }
            start = slash + 1;
        }
    }

    private static boolean endsWith(byte[] b, int off, int len, byte[] suffix) {
        return len >= suffix.length
                && Arrays.equals(b, off + len - suffix.length, off + len, suffix, 0, suffix.length);
    }

    private static Kind kindOfEntry(byte[] b, int off, int len) {
        if (len == 0) {
            return Kind.OTHER;
        }
        return switch (b[off + len - 1]) {
            case 's' -> endsWith(b, off, len, DOT_CLASS) ? Kind.CLASS : Kind.OTHER;
            case 'a' -> endsWith(b, off, len, DOT_JAVA) ? Kind.SOURCE : Kind.OTHER;
            case 'l' -> endsWith(b, off, len, DOT_HTML) ? Kind.HTML : Kind.OTHER;
            default -> Kind.OTHER;
        };
    }

    private static long dosToEpochMillis(int dosDate, int dosTime) {
        int year = ((dosDate >> 9) & 0x7F) + 1980;
        int month = (dosDate >> 5) & 0x0F;
        int day = dosDate & 0x1F;
        int hour = (dosTime >> 11) & 0x1F;
        int minute = (dosTime >> 5) & 0x3F;
        int second = (dosTime & 0x1F) * 2;
        if (month < 1 || month > 12 || day < 1 || day > 31) {
            return 0L;
        }
        try {
            return LocalDateTime.of(year, month, day, hour, minute, second)
                    .atZone(ZoneId.systemDefault())
                    .toInstant()
                    .toEpochMilli();
        } catch (DateTimeException e) {
            return 0L;
        }
    }
}

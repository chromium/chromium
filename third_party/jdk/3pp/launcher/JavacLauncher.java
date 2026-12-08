// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import com.sun.tools.javac.file.CacheFSInfo;
import com.sun.tools.javac.file.FSInfo;
import com.sun.tools.javac.file.JavacFileManager;
import com.sun.tools.javac.main.Arguments;
import com.sun.tools.javac.main.Main;
import com.sun.tools.javac.main.Option;
import com.sun.tools.javac.util.Context;
import com.sun.tools.javac.util.Options;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.Reader;
import java.net.URI; // nocheck
import java.net.URISyntaxException;
import java.nio.file.FileSystems;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.attribute.BasicFileAttributes;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Enumeration;
import java.util.HashSet;
import java.util.List;
import java.util.Optional; // nocheck
import java.util.Set;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

import javax.tools.JavaFileManager;
import javax.tools.JavaFileObject;
import javax.tools.SimpleJavaFileObject;

/**
 * Custom javac launcher used by Chromium's jdk-tools-graalvm and error_prone native-images.
 *
 * <p>When {@code -XDcrFastClassPath} is passed (and not overridden with {@code
 * -XDcrFastClassPath=false}), enables Chromium's classpath optimizations:
 *
 * <ul>
 *   <li>Skips opening every classpath JAR upfront to inspect {@code META-INF/MANIFEST.MF} for
 *       {@code Class-Path} attributes.
 *   <li>Caches parent-directory canonical paths on Linux to avoid repeated {@code realpath}
 *       traversals for shared directory prefixes.
 *   <li>Lazily indexes classpath JARs directly from raw ZIP central directories via {@link
 *       LazyJavacFileManager}.
 *   <li>When {@code -XDcrClassPathUsageOut=<path>} is also passed and compilation succeeds, writes
 *       one line per classpath JAR that was actually used during compilation.
 * </ul>
 *
 * <p>Also accepts {@code .srcjar} files as positional source arguments (or inside {@code @argfile}
 * response files) to read {@code .java} inputs directly in memory, and {@code
 * -XDcrClassOutputJar=<path>} (writing {@code CLASS_OUTPUT} directly to a hermetic {@code
 * ZIP_STORED} JAR, with optional glob filtering and {@code -XDcrClassOutputFilteredJar=<path>}).
 * Without any {@code -XDcr*} flags or {@code .srcjar} inputs, behaves identically to stock OpenJDK
 * {@code javac}.
 */
public class JavacLauncher {
    private static boolean isFastClassPathEnabled(Options options) {
        String val = options.get("crFastClassPath");
        return val != null && !"false".equals(val);
    }

    private static String getOptionValue(Options options, String key) {
        String val = options.get(key);
        if (val == null || val.isEmpty() || key.equals(val)) {
            return null;
        }
        return val;
    }

    public static void main(String[] args) {
        Context context =
                new Context() {
                    @Override
                    public <T> void put(Class<T> clazz, Factory<T> fac) {
                        // Main.compile() calls CacheFSInfo.preRegister(context) after
                        // parsing options and before Locations processes -classpath.
                        if (clazz == FSInfo.class
                                && isFastClassPathEnabled(Options.instance(this))) {
                            put(FSInfo.class, new FastCacheFSInfo());
                            return;
                        }
                        super.put(clazz, fac);
                    }
                };
        // Capture LazyJavacFileManager directly because --release wraps it in a
        // DelegatingJavaFileManager inside Context.
        LazyJavacFileManager[] lazyFmRef = new LazyJavacFileManager[1];
        // Register SrcJarArguments before Main.compile() so positional .srcjar inputs are
        // separated in init(), loaded in validate(), and included in isEmpty()/getFileObjects().
        SrcJarArguments srcJarArgs = new SrcJarArguments(context, lazyFmRef);
        context.put(
                JavaFileManager.class,
                (Context.Factory<JavaFileManager>)
                        c -> {
                            Options options = Options.instance(c);
                            boolean fastCp = isFastClassPathEnabled(options);
                            String outJar = getOptionValue(options, "crClassOutputJar");
                            if (fastCp || outJar != null || srcJarArgs.hasSrcJars()) {
                                LazyJavacFileManager fm =
                                        new LazyJavacFileManager(
                                                c, fastCp, outJar != null ? Path.of(outJar) : null);
                                lazyFmRef[0] = fm;
                                return fm;
                            }
                            return new JavacFileManager(c, /* register= */ true, null);
                        });
        // Main.compile() flushes/closes compilation outputs; skip
        // fileManager.close() since the process exits immediately.
        Main.Result result = new Main("javac").compile(args, context);
        LazyJavacFileManager lazyFm = lazyFmRef[0];
        if (result == Main.Result.OK && lazyFm != null && !srcJarArgs.isEmpty()) {
            Options finalOptions = Options.instance(context);
            try {
                String filteredJar = getOptionValue(finalOptions, "crClassOutputFilteredJar");
                lazyFm.writeClassOutputJar(
                        getOptionValue(finalOptions, "crClassOutputIncludeGlobs"),
                        getOptionValue(finalOptions, "crClassOutputExcludeGlobs"),
                        filteredJar != null ? Path.of(filteredJar) : null,
                        getOptionValue(finalOptions, "crClassOutputFilteredExcludeGlobs"));
            } catch (IOException e) {
                System.err.println("Failed to write class output JAR: " + e);
                System.exit(Main.Result.SYSERR.exitCode);
            }
            String usageOut = getOptionValue(finalOptions, "crClassPathUsageOut");
            if (usageOut != null) {
                try {
                    lazyFm.writeUsedClassPathJars(Path.of(usageOut));
                } catch (IOException e) {
                    System.err.println("Failed to write classpath usage to " + usageOut + ": " + e);
                    System.exit(Main.Result.SYSERR.exitCode);
                }
            }
        }
        System.exit(result.exitCode);
    }

    /**
     * {@link Arguments} subclass that detects positional {@code .srcjar} inputs (including inside
     * {@code @argfile} response files) and reads their {@code .java} compilation units directly in
     * memory without extracting them to disk.
     */
    private static final class SrcJarArguments extends Arguments {
        private final LazyJavacFileManager[] mFileManagerRef;
        private List<String> mSrcJarPaths = List.of();
        private List<JavaFileObject> mSrcJarFiles = List.of();

        SrcJarArguments(Context context, LazyJavacFileManager[] fileManagerRef) {
            super(context);
            mFileManagerRef = fileManagerRef;
        }

        boolean hasSrcJars() {
            return !mSrcJarPaths.isEmpty();
        }

        @Override
        public void init(String ownName, Iterable<String> args) {
            List<String> filtered = new ArrayList<>();
            List<String> srcJars = new ArrayList<>();
            boolean skipNext = false;
            for (String arg : args) {
                if (skipNext) {
                    skipNext = false;
                } else if (arg.startsWith("-")) {
                    Option opt = Option.lookup(arg);
                    // Options with ArgKind.REQUIRED consume the next token unless the value is
                    // attached inline via '=' or ':' (matching Option.findSeparator).
                    skipNext =
                            opt != null
                                    && opt.getArgKind() == Option.ArgKind.REQUIRED
                                    && arg.indexOf('=') < 0
                                    && arg.indexOf(':') < 0;
                } else if (arg.endsWith(".srcjar")) {
                    srcJars.add(arg);
                    continue;
                }
                filtered.add(arg);
            }
            mSrcJarPaths = srcJars;
            super.init(ownName, filtered);
        }

        @Override
        public boolean validate() {
            if (!loadSrcJarFiles()) {
                return false;
            }
            return super.validate();
        }

        @Override
        public boolean isEmpty() {
            return super.isEmpty() && mSrcJarFiles.isEmpty();
        }

        @Override
        public Set<JavaFileObject> getFileObjects() {
            Set<JavaFileObject> fos = super.getFileObjects();
            fos.addAll(mSrcJarFiles);
            return fos;
        }

        private boolean loadSrcJarFiles() {
            if (mSrcJarPaths.isEmpty()) {
                return true;
            }
            List<JavaFileObject> loaded = new ArrayList<>();
            Set<String> seenEntries = new HashSet<>();
            for (String token : mSrcJarPaths) {
                Path jarPath = Path.of(token);
                String jarUri = jarPath.toAbsolutePath().normalize().toUri().toString();
                try (ZipFile zf = new ZipFile(jarPath.toFile())) {
                    Enumeration<? extends ZipEntry> entries = zf.entries();
                    while (entries.hasMoreElements()) {
                        ZipEntry entry = entries.nextElement();
                        String name = entry.getName();
                        while (name.startsWith("/")) {
                            name = name.substring(1);
                        }
                        if (entry.isDirectory() || !name.endsWith(".java")) {
                            continue;
                        }
                        if (!seenEntries.add(name)) {
                            continue;
                        }
                        byte[] bytes;
                        try (InputStream is = zf.getInputStream(entry)) {
                            bytes = is.readAllBytes();
                        }
                        // SimpleJavaFileObject requires a hierarchical URI with non-null
                        // getPath(), while toUri() returns the opaque jar: URI.
                        URI pathUri;
                        URI jarEntryUri;
                        try {
                            pathUri = new URI(null, null, "/" + name, null);
                            jarEntryUri = URI.create("jar:" + jarUri + "!" + pathUri.getRawPath());
                        } catch (URISyntaxException e) {
                            System.err.println(
                                    "Invalid entry URI in srcjar " + token + ": " + name);
                            return false;
                        }
                        loaded.add(
                                new SrcJarJavaFileObject(
                                        pathUri,
                                        jarEntryUri,
                                        name,
                                        bytes,
                                        mFileManagerRef,
                                        Math.max(entry.getTime(), 0L)));
                    }
                } catch (IOException e) {
                    System.err.println("Failed to read srcjar " + token + ": " + e);
                    return false;
                }
            }
            mSrcJarFiles = loaded;
            return true;
        }
    }

    /** In-memory {@link JavaFileObject} for a {@code .java} entry read from a {@code .srcjar}. */
    private static final class SrcJarJavaFileObject extends SimpleJavaFileObject {
        private final URI mJarUri;
        private final String mEntryName;
        private final String mBaseName;
        private final byte[] mBytes;
        private final LazyJavacFileManager[] mFileManagerRef;
        private final long mLastModified;

        SrcJarJavaFileObject(
                URI syntheticUri,
                URI jarUri,
                String entryName,
                byte[] bytes,
                LazyJavacFileManager[] fileManagerRef,
                long lastModified) {
            super(syntheticUri, Kind.SOURCE);
            mJarUri = jarUri;
            mEntryName = entryName;
            int slash = entryName.lastIndexOf('/');
            mBaseName = slash < 0 ? entryName : entryName.substring(slash + 1);
            mBytes = bytes;
            mFileManagerRef = fileManagerRef;
            mLastModified = lastModified;
        }

        @Override
        public URI toUri() {
            return mJarUri;
        }

        @Override
        public String getName() {
            return mEntryName;
        }

        @Override
        public InputStream openInputStream() {
            return new ByteArrayInputStream(mBytes);
        }

        @Override
        public Reader openReader(boolean ignoreEncodingErrors) {
            return mFileManagerRef[0].openSourceReader(openInputStream(), ignoreEncodingErrors);
        }

        @Override
        public CharSequence getCharContent(boolean ignoreEncodingErrors) {
            return mFileManagerRef[0].decodeSourceBytes(this, mBytes, ignoreEncodingErrors);
        }

        @Override
        public long getLastModified() {
            return mLastModified;
        }

        @Override
        public boolean isNameCompatible(String simpleName, Kind kind) {
            return kind == Kind.SOURCE && mBaseName.equals(simpleName + Kind.SOURCE.extension);
        }
    }

    /**
     * {@link CacheFSInfo} subclass that skips manifest {@code Class-Path} expansion and caches
     * parent-directory canonical paths on Linux so {@code Locations.SearchPath.addFile} does not
     * repeat {@code realpath}/{@code readlink} traversal of shared directory prefixes for every
     * classpath JAR.
     */
    private static final class FastCacheFSInfo extends CacheFSInfo {
        private static final boolean IS_LINUX =
                System.getProperty("os.name", "").startsWith("Linux");

        private final Path mCwdRealPath;
        private final Set<Path> mNonSymlinkPaths = Collections.synchronizedSet(new HashSet<>());

        FastCacheFSInfo() {
            mCwdRealPath = IS_LINUX ? super.getCanonicalFile(Path.of("")) : null;
        }

        @Override
        public List<Path> getJarClassPath(Path file) {
            return List.of();
        }

        @Override
        protected Optional<BasicFileAttributes> maybeReadAttributes(Path file) {
            if (!IS_LINUX || file.getFileSystem() != FileSystems.getDefault()) {
                return super.maybeReadAttributes(file);
            }
            try {
                BasicFileAttributes attrs =
                        Files.readAttributes(
                                file, BasicFileAttributes.class, LinkOption.NOFOLLOW_LINKS);
                if (!attrs.isSymbolicLink()) {
                    mNonSymlinkPaths.add(file);
                    return Optional.of(attrs);
                }
                return Optional.of(Files.readAttributes(file, BasicFileAttributes.class));
            } catch (IOException e) {
                return Optional.empty();
            }
        }

        @Override
        public Path getCanonicalFile(Path file) {
            if (!IS_LINUX || file.getFileSystem() != FileSystems.getDefault()) {
                return super.getCanonicalFile(file);
            }
            Path cached = canonicalPathCache.get(file);
            if (cached != null) {
                return cached;
            }
            Path resolved = resolveCanonical(file);
            canonicalPathCache.putIfAbsent(file, resolved);
            return resolved;
        }

        private Path resolveCanonical(Path file) {
            Path cur = file.isAbsolute() ? file.getRoot() : mCwdRealPath;
            int count = file.getNameCount();
            for (int i = 0; i < count; i++) {
                Path seg = file.getName(i);
                String s = seg.toString();
                if (s.isEmpty() || ".".equals(s)) {
                    continue;
                }
                if ("..".equals(s)) {
                    // cur is already canonical (contains no symlinks), so moving to its
                    // parent matches POSIX realpath semantics.
                    Path parent = cur.getParent();
                    if (parent != null) {
                        cur = parent;
                    }
                    continue;
                }
                Path next = cur.resolve(seg);
                if (i == count - 1 && mNonSymlinkPaths.contains(file)) {
                    cur = next;
                    continue;
                }
                Path cached = canonicalPathCache.get(next);
                if (cached != null) {
                    cur = cached;
                    continue;
                }
                try {
                    BasicFileAttributes attrs =
                            Files.readAttributes(
                                    next, BasicFileAttributes.class, LinkOption.NOFOLLOW_LINKS);
                    Path resolved = attrs.isSymbolicLink() ? next.toRealPath() : next;
                    canonicalPathCache.putIfAbsent(next, resolved);
                    cur = resolved;
                } catch (IOException e) {
                    return super.getCanonicalFile(file);
                }
            }
            return cur;
        }

        @Override
        public void clearCache() {
            super.clearCache();
            mNonSymlinkPaths.clear();
        }
    }
}

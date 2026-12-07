package io.github.fomt.recomp;

public final class NativeImporter {
    static {
        System.loadLibrary("fomtimport");
    }

    public interface Callback {
        void progress(String phase, long done, long total, String item);
        void log(String line);
    }

    public static native int run(
            String outDir,
            String[] names,
            int[] fds,
            String titleId,
            boolean verify,
            boolean keepExefs,
            Callback callback
    );

    public static native void cancel();

    public static native String lastError();

    private NativeImporter() {}
}

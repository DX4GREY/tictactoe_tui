package com.dx4white.tictactoe;

public final class PtyBridge {
    static {
        System.loadLibrary("pty_bridge");
    }

    private PtyBridge() {}

    /** Returns {masterFd, childPid} or null on failure. */
    public static native int[] spawn(String binPath, String homeDir, int cols, int rows);

    public static native int read(int fd, byte[] buf);

    public static native int write(int fd, byte[] data, int len);

    public static native void resize(int fd, int pid, int cols, int rows);

    public static native void close(int fd, int pid);
}

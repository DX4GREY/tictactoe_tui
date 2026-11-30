package com.dx4white.tictactoe;

import android.app.Activity;
import android.content.Context;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.InputMethodManager;
import android.widget.Button;
import android.widget.LinearLayout;

import java.io.File;
import java.nio.charset.StandardCharsets;

/**
 * Fullscreen Android host for the native TicTacToe TUI binary.
 * Runs libtictactoe_bin.so in a real PTY and renders its 256-color ANSI output
 * in TerminalView alongside an ergonomic on-screen control dock.
 */
public final class MainActivity extends Activity implements TerminalView.Listener {
    private TerminalEmulator emulator;
    private TerminalView terminalView;

    private volatile int ptyFd = -1;
    private volatile int childPid = -1;
    private Thread readerThread;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        emulator = new TerminalEmulator(56, 22);
        terminalView = new TerminalView(this, emulator, this);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.parseColor("#141414"));

        LinearLayout.LayoutParams termLp = new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, 0, 1.0f);
        root.addView(terminalView, termLp);

        root.addView(buildControlDock());
        setContentView(root);
        terminalView.requestFocus();
    }

    private View buildControlDock() {
        float dp = getResources().getDisplayMetrics().density;
        LinearLayout dock = new LinearLayout(this);
        dock.setOrientation(LinearLayout.VERTICAL);
        dock.setBackgroundColor(Color.parseColor("#181A20"));
        int pad = (int) (6 * dp);
        dock.setPadding(pad, pad, pad, pad);

        // Row 1: Action keys (Esc, Chat, Undo, Restart, Keyboard)
        LinearLayout row1 = new LinearLayout(this);
        row1.setOrientation(LinearLayout.HORIZONTAL);
        row1.setGravity(Gravity.CENTER);
        row1.addView(makeKey("ESC", new byte[]{0x1B}, "#2B2F3A", "#E6E6E6"));
        row1.addView(makeKey("CHAT", new byte[]{'t'}, "#2B2F3A", "#00E5FF"));
        row1.addView(makeKey("UNDO", new byte[]{'u'}, "#2B2F3A", "#E6E6E6"));
        row1.addView(makeKey("RESET", new byte[]{'r'}, "#2B2F3A", "#E6E6E6"));
        Button kbBtn = makeKey("KB", null, "#2B2F3A", "#FFD54F");
        kbBtn.setOnClickListener(v -> toggleKeyboard());
        row1.addView(kbBtn);
        dock.addView(row1, new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        // Row 2: D-Pad + Enter
        LinearLayout row2 = new LinearLayout(this);
        row2.setOrientation(LinearLayout.HORIZONTAL);
        row2.setGravity(Gravity.CENTER);
        LinearLayout.LayoutParams row2Lp = new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        row2Lp.topMargin = (int) (4 * dp);

        row2.addView(makeKey("\u2190", new byte[]{0x1B, '[', 'D'}, "#232732", "#FFFFFF"));
        row2.addView(makeKey("\u2191", new byte[]{0x1B, '[', 'A'}, "#232732", "#FFFFFF"));
        row2.addView(makeKey("\u2193", new byte[]{0x1B, '[', 'B'}, "#232732", "#FFFFFF"));
        row2.addView(makeKey("\u2192", new byte[]{0x1B, '[', 'C'}, "#232732", "#FFFFFF"));
        row2.addView(makeKey("ENTER", new byte[]{'\r'}, "#00838F", "#FFFFFF"));
        dock.addView(row2, row2Lp);

        return dock;
    }

    private Button makeKey(String label, final byte[] seq, String bgHex, String fgHex) {
        float dp = getResources().getDisplayMetrics().density;
        Button b = new Button(this);
        b.setText(label);
        b.setAllCaps(false);
        b.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
        b.setTextSize(13f);
        b.setTextColor(Color.parseColor(fgHex));
        b.setMinWidth(0);
        b.setMinimumWidth(0);
        b.setMinHeight((int) (40 * dp));
        b.setMinimumHeight((int) (40 * dp));
        b.setPadding((int) (6 * dp), (int) (4 * dp), (int) (6 * dp), (int) (4 * dp));

        GradientDrawable gd = new GradientDrawable();
        gd.setColor(Color.parseColor(bgHex));
        gd.setCornerRadius(6f * dp);
        gd.setStroke((int) Math.max(1f, dp), Color.parseColor("#383E4C"));
        b.setBackground(gd);

        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
            0, (int) (42 * dp), 1.0f);
        int m = (int) (3 * dp);
        lp.setMargins(m, 0, m, 0);
        b.setLayoutParams(lp);

        if (seq != null) {
            b.setOnClickListener(v -> sendInput(seq));
        }
        return b;
    }

    private void toggleKeyboard() {
        terminalView.requestFocus();
        InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
        if (imm != null) {
            imm.toggleSoftInput(InputMethodManager.SHOW_FORCED, 0);
        }
    }

    private synchronized void startNativeBinary(int cols, int rows) {
        if (ptyFd >= 0) return;

        String nativeDir = getApplicationInfo().nativeLibraryDir;
        File bin = new File(nativeDir, "libtictactoe_bin.so");
        String homeDir = getFilesDir().getAbsolutePath();

        int[] res = PtyBridge.spawn(bin.getAbsolutePath(), homeDir, cols, rows);
        if (res == null || res.length < 2) {
            emulator.feed("\r\nFailed to start native binary: " + bin.getAbsolutePath() + "\r\n");
            terminalView.postInvalidate();
            return;
        }
        ptyFd = res[0];
        childPid = res[1];

        readerThread = new Thread(() -> {
            byte[] buf = new byte[8192];
            while (ptyFd >= 0) {
                int n = PtyBridge.read(ptyFd, buf);
                if (n <= 0) break;
                String chunk = new String(buf, 0, n, StandardCharsets.UTF_8);
                if (emulator.feed(chunk) || !emulator.isSyncHeld()) {
                    terminalView.postInvalidate();
                }
            }
            // Binary exited cleanly (e.g., user selected Quit): close activity
            runOnUiThread(() -> {
                if (!isFinishing()) finish();
            });
        }, "tictactoe-pty-reader");
        readerThread.start();
    }

    private void sendInput(byte[] bytes) {
        final int fd = ptyFd;
        if (fd < 0 || bytes == null || bytes.length == 0) return;
        PtyBridge.write(fd, bytes, bytes.length);
    }

    @Override
    public void onTerminalResize(int cols, int rows) {
        if (ptyFd < 0) {
            startNativeBinary(cols, rows);
        } else {
            PtyBridge.resize(ptyFd, childPid, cols, rows);
        }
    }

    @Override
    public void onTerminalInput(byte[] bytes) {
        sendInput(bytes);
    }

    @Override
    public void onBackPressed() {
        // Send Esc to the TUI so Back navigates menus naturally instead of killing the app
        sendInput(new byte[]{0x1B});
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        int fd = ptyFd;
        int pid = childPid;
        ptyFd = -1;
        childPid = -1;
        if (fd >= 0 || pid > 0) {
            PtyBridge.close(fd, pid);
        }
    }
}

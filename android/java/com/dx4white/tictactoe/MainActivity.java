package com.dx4white.tictactoe;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.LinearLayout;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/**
 * Fullscreen Android host for the native TicTacToe TUI binary.
 * Runs libtictactoe_bin.so in a real PTY and provides both a built-in
 * ergonomic game control pad and a built-in QWERTY/symbols terminal keyboard.
 */
public final class MainActivity extends Activity implements TerminalView.Listener {
    private TerminalEmulator emulator;
    private TerminalView terminalView;

    private LinearLayout gamePadView;
    private LinearLayout keyboardView;
    private final List<Button> letterButtons = new ArrayList<>();
    private final List<Button> symRow1Buttons = new ArrayList<>();
    private final List<Button> symRow2Buttons = new ArrayList<>();
    private final List<Button> symRow3Buttons = new ArrayList<>();
    private Button shiftBtn;
    private Button mode123Btn;

    private boolean keyboardVisible = false;
    private boolean shiftOn = false;
    private boolean symMode = false;

    private final Handler repeatHandler = new Handler(Looper.getMainLooper());
    private Runnable activeRepeat = null;

    private volatile int ptyFd = -1;
    private volatile int childPid = -1;
    private Thread readerThread;

    private static final String[] ROW1_ALPHA = {"q","w","e","r","t","y","u","i","o","p"};
    private static final String[] ROW2_ALPHA = {"a","s","d","f","g","h","j","k","l"};
    private static final String[] ROW3_ALPHA = {"z","x","c","v","b","n","m"};

    private static final String[] ROW1_SYM   = {"1","2","3","4","5","6","7","8","9","0"};
    private static final String[] ROW2_SYM   = {"@","#","$","%","&","-","_",":","/"};
    private static final String[] ROW3_SYM   = {".",",","!","?","'","\"","+"};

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

        gamePadView = buildGamePad();
        keyboardView = buildBuiltInKeyboard();
        keyboardView.setVisibility(View.GONE);

        root.addView(gamePadView);
        root.addView(keyboardView);

        setContentView(root);
        terminalView.requestFocus();
    }

    private LinearLayout buildGamePad() {
        float dp = getResources().getDisplayMetrics().density;
        LinearLayout dock = new LinearLayout(this);
        dock.setOrientation(LinearLayout.VERTICAL);
        dock.setBackgroundColor(Color.parseColor("#16181F"));
        int pad = (int) (6 * dp);
        dock.setPadding(pad, pad, pad, pad);

        // Top strip: Action keys (ESC, CHAT, UNDO, RESET, ABC)
        LinearLayout row1 = makeRow(0);
        row1.addView(makeSeqKey("ESC", new byte[]{0x1B}, "#262B36", "#E6E6E6", 1.0f, 38, false));

        Button chatBtn = makeStyledButton("CHAT", "#262B36", "#00E5FF", 1.1f, 38, 12.5f);
        chatBtn.setOnClickListener(v -> {
            v.performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP);
            sendInput(new byte[]{'t'});
            setKeyboardVisible(true);
        });
        row1.addView(chatBtn);

        row1.addView(makeSeqKey("UNDO", new byte[]{'u'}, "#262B36", "#E6E6E6", 1.0f, 38, false));
        row1.addView(makeSeqKey("RESET", new byte[]{'r'}, "#262B36", "#E6E6E6", 1.0f, 38, false));

        Button kbBtn = makeStyledButton("ABC", "#2E3545", "#FFD54F", 1.0f, 38, 12.5f);
        kbBtn.setOnClickListener(v -> {
            v.performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP);
            setKeyboardVisible(true);
        });
        row1.addView(kbBtn);
        dock.addView(row1);

        // Bottom area: Left = 3x3 Cross D-Pad, Right = Large ENTER & ESC/BACK cluster
        LinearLayout padArea = new LinearLayout(this);
        padArea.setOrientation(LinearLayout.HORIZONTAL);
        padArea.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams padAreaLp = new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        padAreaLp.topMargin = (int) (6 * dp);

        // Cross D-Pad (3 rows x 3 columns)
        LinearLayout dpad = new LinearLayout(this);
        dpad.setOrientation(LinearLayout.VERTICAL);
        dpad.setGravity(Gravity.CENTER);
        int cellSize = (int) (42 * dp);
        int gap = (int) (3 * dp);

        // D-Pad Row 1: [ ] [↑] [ ]
        LinearLayout dpTop = new LinearLayout(this);
        dpTop.setOrientation(LinearLayout.HORIZONTAL);
        dpTop.setGravity(Gravity.CENTER);
        dpTop.addView(makeFixedSpacer(cellSize, cellSize, gap));
        dpTop.addView(makeFixedSeqKey("\u2191", new byte[]{0x1B, '[', 'A'}, "#202530", "#FFFFFF", cellSize, cellSize, gap, true));
        dpTop.addView(makeFixedSpacer(cellSize, cellSize, gap));
        dpad.addView(dpTop);

        // D-Pad Row 2: [←] [●] [→]
        LinearLayout dpMid = new LinearLayout(this);
        dpMid.setOrientation(LinearLayout.HORIZONTAL);
        dpMid.setGravity(Gravity.CENTER);
        dpMid.addView(makeFixedSeqKey("\u2190", new byte[]{0x1B, '[', 'D'}, "#202530", "#FFFFFF", cellSize, cellSize, gap, true));
        View centerHub = new View(this);
        GradientDrawable hubBg = new GradientDrawable();
        hubBg.setColor(Color.parseColor("#1C202A"));
        hubBg.setCornerRadius(6f * dp);
        centerHub.setBackground(hubBg);
        LinearLayout.LayoutParams hubLp = new LinearLayout.LayoutParams(cellSize, cellSize);
        hubLp.setMargins(gap, gap, gap, gap);
        centerHub.setLayoutParams(hubLp);
        dpMid.addView(centerHub);
        dpMid.addView(makeFixedSeqKey("\u2192", new byte[]{0x1B, '[', 'C'}, "#202530", "#FFFFFF", cellSize, cellSize, gap, true));
        dpad.addView(dpMid);

        // D-Pad Row 3: [ ] [↓] [ ]
        LinearLayout dpBot = new LinearLayout(this);
        dpBot.setOrientation(LinearLayout.HORIZONTAL);
        dpBot.setGravity(Gravity.CENTER);
        dpBot.addView(makeFixedSpacer(cellSize, cellSize, gap));
        dpBot.addView(makeFixedSeqKey("\u2193", new byte[]{0x1B, '[', 'B'}, "#202530", "#FFFFFF", cellSize, cellSize, gap, true));
        dpBot.addView(makeFixedSpacer(cellSize, cellSize, gap));
        dpad.addView(dpBot);

        LinearLayout.LayoutParams dpadLp = new LinearLayout.LayoutParams(
            0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.15f);
        padArea.addView(dpad, dpadLp);

        // Right side: Large ENTER button
        LinearLayout rightCol = new LinearLayout(this);
        rightCol.setOrientation(LinearLayout.VERTICAL);
        rightCol.setGravity(Gravity.CENTER);
        LinearLayout.LayoutParams rightLp = new LinearLayout.LayoutParams(
            0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f);
        rightLp.leftMargin = (int) (8 * dp);

        Button enterBtn = makeFixedSeqKey("ENTER", new byte[]{'\r'}, "#00838F", "#FFFFFF",
            ViewGroup.LayoutParams.MATCH_PARENT, (int) (68 * dp), (int) (4 * dp), false);
        enterBtn.setTextSize(15f);
        rightCol.addView(enterBtn);
        padArea.addView(rightCol, rightLp);

        dock.addView(padArea, padAreaLp);
        return dock;
    }

    private View makeFixedSpacer(int w, int h, int margin) {
        View v = new View(this);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(w, h);
        lp.setMargins(margin, margin, margin, margin);
        v.setLayoutParams(lp);
        return v;
    }

    private Button makeFixedSeqKey(String label, final byte[] seq, String bgHex, String fgHex,
                                   int w, int h, int margin, boolean repeatable) {
        Button b = makeSeqKey(label, seq, bgHex, fgHex, 1.0f, 40, repeatable);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(w, h);
        lp.setMargins(margin, margin, margin, margin);
        b.setLayoutParams(lp);
        return b;
    }

    private LinearLayout buildBuiltInKeyboard() {
        float dp = getResources().getDisplayMetrics().density;
        LinearLayout kb = new LinearLayout(this);
        kb.setOrientation(LinearLayout.VERTICAL);
        kb.setBackgroundColor(Color.parseColor("#14161C"));
        int pad = (int) (4 * dp);
        kb.setPadding(pad, pad, pad, pad);

        // Top utility bar: ESC, arrows, GAME pad toggle
        LinearLayout nav = makeRow(0);
        nav.addView(makeSeqKey("ESC", new byte[]{0x1B}, "#262B36", "#E6E6E6", 1.1f, 34, false));
        nav.addView(makeSeqKey("\u2190", new byte[]{0x1B, '[', 'D'}, "#202530", "#FFFFFF", 1.0f, 34, true));
        nav.addView(makeSeqKey("\u2191", new byte[]{0x1B, '[', 'A'}, "#202530", "#FFFFFF", 1.0f, 34, true));
        nav.addView(makeSeqKey("\u2193", new byte[]{0x1B, '[', 'B'}, "#202530", "#FFFFFF", 1.0f, 34, true));
        nav.addView(makeSeqKey("\u2192", new byte[]{0x1B, '[', 'C'}, "#202530", "#FFFFFF", 1.0f, 34, true));
        Button gameBtn = makeStyledButton("GAME", "#2E3545", "#48E596", 1.25f, 34, 12f);
        gameBtn.setOnClickListener(v -> {
            v.performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP);
            setKeyboardVisible(false);
        });
        nav.addView(gameBtn);
        kb.addView(nav);

        // Row 1: q..p / 1..0
        LinearLayout r1 = makeRow(4);
        for (int i = 0; i < ROW1_ALPHA.length; i++) {
            final int idx = i;
            Button b = makeCharKey(ROW1_ALPHA[i], 1.0f, 40, () -> {
                String ch = symMode ? ROW1_SYM[idx] : (shiftOn ? ROW1_ALPHA[idx].toUpperCase() : ROW1_ALPHA[idx]);
                sendChar(ch);
            });
            symRow1Buttons.add(b);
            letterButtons.add(b);
            r1.addView(b);
        }
        kb.addView(r1);

        // Row 2: a..l / symbols
        LinearLayout r2 = makeRow(4);
        int sidePad = (int) (12 * dp);
        r2.setPadding(sidePad, 0, sidePad, 0);
        for (int i = 0; i < ROW2_ALPHA.length; i++) {
            final int idx = i;
            Button b = makeCharKey(ROW2_ALPHA[i], 1.0f, 40, () -> {
                String ch = symMode ? ROW2_SYM[idx] : (shiftOn ? ROW2_ALPHA[idx].toUpperCase() : ROW2_ALPHA[idx]);
                sendChar(ch);
            });
            symRow2Buttons.add(b);
            letterButtons.add(b);
            r2.addView(b);
        }
        kb.addView(r2);

        // Row 3: Shift + z..m + Backspace
        LinearLayout r3 = makeRow(4);
        shiftBtn = makeStyledButton("\u21e7", "#2B3140", "#E6E6E6", 1.45f, 40, 15f);
        shiftBtn.setOnClickListener(v -> {
            v.performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP);
            if (symMode) {
                symMode = false;
                shiftOn = false;
            } else {
                shiftOn = !shiftOn;
            }
            refreshKeyLabels();
        });
        r3.addView(shiftBtn);

        for (int i = 0; i < ROW3_ALPHA.length; i++) {
            final int idx = i;
            Button b = makeCharKey(ROW3_ALPHA[i], 1.0f, 40, () -> {
                String ch = symMode ? ROW3_SYM[idx] : (shiftOn ? ROW3_ALPHA[idx].toUpperCase() : ROW3_ALPHA[idx]);
                sendChar(ch);
            });
            symRow3Buttons.add(b);
            letterButtons.add(b);
            r3.addView(b);
        }

        r3.addView(makeSeqKey("\u232b", new byte[]{0x7F}, "#3A2830", "#FF8A80", 1.45f, 40, true));
        kb.addView(r3);

        // Row 4: 123, '.', SPACE, ENTER
        LinearLayout r4 = makeRow(4);
        mode123Btn = makeStyledButton("123", "#2B3140", "#FFD54F", 1.5f, 42, 12.5f);
        mode123Btn.setOnClickListener(v -> {
            v.performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP);
            symMode = !symMode;
            shiftOn = false;
            refreshKeyLabels();
        });
        r4.addView(mode123Btn);

        r4.addView(makeCharKey(".", 1.0f, 42, () -> sendChar(".")));
        r4.addView(makeSeqKey("SPACE", new byte[]{' '}, "#222733", "#C8CDD8", 3.6f, 42, false));
        r4.addView(makeSeqKey("ENTER", new byte[]{'\r'}, "#00838F", "#FFFFFF", 1.8f, 42, false));
        kb.addView(r4);

        return kb;
    }

    private void setKeyboardVisible(boolean visible) {
        if (keyboardVisible == visible) return;
        keyboardVisible = visible;
        gamePadView.setVisibility(visible ? View.GONE : View.VISIBLE);
        keyboardView.setVisibility(visible ? View.VISIBLE : View.GONE);
    }

    private void sendChar(String ch) {
        sendInput(ch.getBytes(StandardCharsets.UTF_8));
        if (shiftOn && !symMode) {
            shiftOn = false;
            refreshKeyLabels();
        }
    }

    private void refreshKeyLabels() {
        for (int i = 0; i < symRow1Buttons.size(); i++) {
            symRow1Buttons.get(i).setText(symMode ? ROW1_SYM[i] : (shiftOn ? ROW1_ALPHA[i].toUpperCase() : ROW1_ALPHA[i]));
        }
        for (int i = 0; i < symRow2Buttons.size(); i++) {
            symRow2Buttons.get(i).setText(symMode ? ROW2_SYM[i] : (shiftOn ? ROW2_ALPHA[i].toUpperCase() : ROW2_ALPHA[i]));
        }
        for (int i = 0; i < symRow3Buttons.size(); i++) {
            symRow3Buttons.get(i).setText(symMode ? ROW3_SYM[i] : (shiftOn ? ROW3_ALPHA[i].toUpperCase() : ROW3_ALPHA[i]));
        }
        shiftBtn.setTextColor(Color.parseColor(shiftOn ? "#00E5FF" : "#E6E6E6"));
        mode123Btn.setText(symMode ? "ABC" : "123");
    }

    private LinearLayout makeRow(int topMarginDp) {
        float dp = getResources().getDisplayMetrics().density;
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = (int) (topMarginDp * dp);
        row.setLayoutParams(lp);
        return row;
    }

    private Button makeStyledButton(String label, String bgHex, String fgHex,
                                    float weight, int heightDp, float textSp) {
        float dp = getResources().getDisplayMetrics().density;
        Button b = new Button(this);
        b.setText(label);
        b.setAllCaps(false);
        b.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
        b.setTextSize(textSp);
        b.setTextColor(Color.parseColor(fgHex));
        b.setMinWidth(0);
        b.setMinimumWidth(0);
        b.setMinHeight((int) (heightDp * dp));
        b.setMinimumHeight((int) (heightDp * dp));
        b.setPadding((int) (2 * dp), 0, (int) (2 * dp), 0);

        GradientDrawable normal = new GradientDrawable();
        normal.setColor(Color.parseColor(bgHex));
        normal.setCornerRadius(6f * dp);
        normal.setStroke((int) Math.max(1f, dp), Color.parseColor("#353B49"));

        GradientDrawable pressed = new GradientDrawable();
        pressed.setColor(Color.parseColor("#3E4A61"));
        pressed.setCornerRadius(6f * dp);
        pressed.setStroke((int) Math.max(1f, dp), Color.parseColor("#00E5FF"));

        StateListDrawable states = new StateListDrawable();
        states.addState(new int[]{android.R.attr.state_pressed}, pressed);
        states.addState(new int[]{}, normal);
        b.setBackground(states);

        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, (int) (heightDp * dp), weight);
        int m = (int) (2 * dp);
        lp.setMargins(m, 0, m, 0);
        b.setLayoutParams(lp);
        return b;
    }

    private Button makeCharKey(String label, float weight, int heightDp, final Runnable action) {
        Button b = makeStyledButton(label, "#222733", "#F0F2F7", weight, heightDp, 14f);
        b.setOnClickListener(v -> {
            v.performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP);
            action.run();
        });
        return b;
    }

    private Button makeSeqKey(String label, final byte[] seq, String bgHex, String fgHex,
                              float weight, int heightDp, boolean repeatable) {
        Button b = makeStyledButton(label, bgHex, fgHex, weight, heightDp, label.length() == 1 ? 15f : 12.5f);
        if (!repeatable) {
            b.setOnClickListener(v -> {
                v.performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP);
                sendInput(seq);
            });
        } else {
            b.setOnTouchListener((v, ev) -> {
                switch (ev.getAction()) {
                    case MotionEvent.ACTION_DOWN:
                        v.setPressed(true);
                        v.performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP);
                        sendInput(seq);
                        stopRepeat();
                        activeRepeat = new Runnable() {
                            @Override
                            public void run() {
                                sendInput(seq);
                                repeatHandler.postDelayed(this, 65);
                            }
                        };
                        repeatHandler.postDelayed(activeRepeat, 300);
                        return true;
                    case MotionEvent.ACTION_UP:
                    case MotionEvent.ACTION_CANCEL:
                        v.setPressed(false);
                        stopRepeat();
                        return true;
                    default:
                        return false;
                }
            });
        }
        return b;
    }

    private void stopRepeat() {
        if (activeRepeat != null) {
            repeatHandler.removeCallbacks(activeRepeat);
            activeRepeat = null;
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
        if (keyboardVisible) {
            setKeyboardVisible(false);
        } else {
            sendInput(new byte[]{0x1B});
        }
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        stopRepeat();
        int fd = ptyFd;
        int pid = childPid;
        ptyFd = -1;
        childPid = -1;
        if (fd >= 0 || pid > 0) {
            PtyBridge.close(fd, pid);
        }
    }
}

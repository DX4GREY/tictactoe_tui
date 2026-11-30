package com.dx4white.tictactoe;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.text.InputType;
import android.view.KeyEvent;
import android.view.View;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;

import java.nio.charset.StandardCharsets;

/**
 * Hardware-accelerated terminal viewport rendering the 256-color framebuffer
 * with crisp monospace typography, automatic grid sizing, and soft-IME input.
 */
public final class TerminalView extends View {
    public interface Listener {
        void onTerminalResize(int cols, int rows);
        void onTerminalInput(byte[] bytes);
    }

    private final TerminalEmulator emulator;
    private final Listener listener;

    private final Paint bgPaint = new Paint();
    private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
    private final Paint linePaint = new Paint();

    private final Typeface tfNormal = Typeface.MONOSPACE;
    private final Typeface tfBold = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD);
    private final Typeface tfItalic = Typeface.create(Typeface.MONOSPACE, Typeface.ITALIC);
    private final Typeface tfBoldItalic = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD_ITALIC);

    private float cellW = 18f;
    private float cellH = 30f;
    private float baselineOff = 22f;
    private float offsetX = 0f;
    private float offsetY = 0f;
    private int lastCols = 0;
    private int lastRows = 0;

    public TerminalView(Context context, TerminalEmulator emulator, Listener listener) {
        super(context);
        this.emulator = emulator;
        this.listener = listener;
        setFocusable(true);
        setFocusableInTouchMode(true);
        setBackgroundColor(TerminalEmulator.DEFAULT_BG);
        textPaint.setTypeface(tfNormal);
        configureFont(14f * getResources().getDisplayMetrics().scaledDensity);
    }

    private void configureFont(float textSizePx) {
        textPaint.setTextSize(textSizePx);
        textPaint.setTypeface(tfNormal);
        float wNorm = textPaint.measureText("M");
        textPaint.setTypeface(tfBold);
        float wBold = textPaint.measureText("M");
        textPaint.setTypeface(tfNormal);
        cellW = Math.max(4f, (float) Math.ceil(Math.max(wNorm, wBold)));
        Paint.FontMetrics fm = textPaint.getFontMetrics();
        cellH = Math.max(8f, (float) Math.ceil(fm.descent - fm.ascent + fm.leading));
        baselineOff = -fm.ascent;
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        if (w <= 0 || h <= 0) return;

        // Fit every TUI screen cleanly (Main Menu H=20, Help W=76, Online + Chat, 8x8 board)
        // with zero horizontal or vertical overflow, independent of system font scaling.
        final int minCols = (w > h) ? 80 : 64;
        final int minRows = 24;

        float padPx = 4f * getResources().getDisplayMetrics().density;
        float availW = Math.max(64f, w - padPx * 2f);
        float availH = Math.max(64f, h - padPx * 2f);

        // Probe metrics at 32px to estimate ideal font size for both width and height
        configureFont(32f);
        float sizeByW = 32f * (availW / (minCols * cellW));
        float sizeByH = 32f * (availH / (minRows * cellH));
        float idealSize = Math.min(sizeByW, sizeByH);

        float maxSize = 24f * getResources().getDisplayMetrics().density;
        float minSize = 6f;
        idealSize = Math.max(minSize, Math.min(maxSize, idealSize));
        configureFont(idealSize);

        // Fine-tune downward in 0.5px steps so minCols x minRows is guaranteed to fit inside availW x availH
        while (((int) (availW / cellW) < minCols || (int) (availH / cellH) < minRows) && idealSize > minSize) {
            idealSize = Math.max(minSize, idealSize - 0.5f);
            configureFont(idealSize);
        }

        // Never exceed actual available pixels -> zero overflow/clipping
        int cols = Math.max(1, (int) (availW / cellW));
        int rows = Math.max(1, (int) (availH / cellH));
        offsetX = Math.max(0f, (w - cols * cellW) / 2f);
        offsetY = Math.max(0f, (h - rows * cellH) / 2f);

        if (cols != lastCols || rows != lastRows) {
            lastCols = cols;
            lastRows = rows;
            emulator.resize(cols, rows);
            if (listener != null) listener.onTerminalResize(cols, rows);
        }
        invalidate();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        canvas.drawColor(TerminalEmulator.DEFAULT_BG);
        TerminalEmulator.Snapshot snap = emulator.snapshot();
        final int cols = snap.cols;
        final int rows = snap.rows;
        final char[] chBuf = new char[2];

        for (int r = 0; r < rows; r++) {
            float y = offsetY + r * cellH;
            int base = r * cols;
            for (int c = 0; c < cols; c++) {
                int idx = base + c;
                int code = snap.codepoints[idx];
                int fgCol = snap.fg[idx];
                int bgCol = snap.bg[idx];
                int at = snap.attr[idx] & 0xFF;

                if ((at & TerminalEmulator.ATTR_REVERSE) != 0) {
                    int tmp = fgCol;
                    fgCol = bgCol;
                    bgCol = tmp;
                }
                if ((at & TerminalEmulator.ATTR_DIM) != 0) {
                    int red = (int) (((fgCol >> 16) & 0xFF) * 0.72f);
                    int grn = (int) (((fgCol >> 8) & 0xFF) * 0.72f);
                    int blu = (int) ((fgCol & 0xFF) * 0.72f);
                    fgCol = 0xFF000000 | (red << 16) | (grn << 8) | blu;
                }

                float x = offsetX + c * cellW;
                if (bgCol != TerminalEmulator.DEFAULT_BG) {
                    bgPaint.setColor(bgCol);
                    canvas.drawRect(x, y, x + cellW + 0.5f, y + cellH + 0.5f, bgPaint);
                }

                if (code != ' ' && code != 0) {
                    boolean bold = (at & TerminalEmulator.ATTR_BOLD) != 0;
                    boolean italic = (at & TerminalEmulator.ATTR_ITALIC) != 0;
                    textPaint.setTypeface(bold ? (italic ? tfBoldItalic : tfBold)
                                               : (italic ? tfItalic : tfNormal));
                    textPaint.setColor(fgCol);
                    int count = Character.toChars(code, chBuf, 0);
                    canvas.drawText(chBuf, 0, count, x, y + baselineOff, textPaint);
                }

                if ((at & TerminalEmulator.ATTR_UNDERLINE) != 0) {
                    linePaint.setColor(fgCol);
                    linePaint.setStrokeWidth(Math.max(1f, cellH * 0.06f));
                    float uy = y + cellH - 2f;
                    canvas.drawLine(x, uy, x + cellW, uy, linePaint);
                }
            }
        }
    }

    @Override
    public boolean onCheckIsTextEditor() {
        // Built-in on-screen keyboard handles all touch typing without system IME interference.
        return false;
    }

    @Override
    public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
        return null;
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (listener == null) return super.onKeyDown(keyCode, event);
        switch (keyCode) {
            case KeyEvent.KEYCODE_DPAD_UP:
                listener.onTerminalInput(new byte[]{0x1B, '[', 'A'});
                return true;
            case KeyEvent.KEYCODE_DPAD_DOWN:
                listener.onTerminalInput(new byte[]{0x1B, '[', 'B'});
                return true;
            case KeyEvent.KEYCODE_DPAD_RIGHT:
                listener.onTerminalInput(new byte[]{0x1B, '[', 'C'});
                return true;
            case KeyEvent.KEYCODE_DPAD_LEFT:
                listener.onTerminalInput(new byte[]{0x1B, '[', 'D'});
                return true;
            case KeyEvent.KEYCODE_ENTER:
            case KeyEvent.KEYCODE_NUMPAD_ENTER:
            case KeyEvent.KEYCODE_DPAD_CENTER:
                listener.onTerminalInput(new byte[]{'\r'});
                return true;
            case KeyEvent.KEYCODE_DEL:
                listener.onTerminalInput(new byte[]{0x7F});
                return true;
            case KeyEvent.KEYCODE_ESCAPE:
                listener.onTerminalInput(new byte[]{0x1B});
                return true;
            case KeyEvent.KEYCODE_TAB:
                listener.onTerminalInput(new byte[]{'\t'});
                return true;
            default: {
                int uni = event.getUnicodeChar();
                if (uni > 0) {
                    String s = new String(Character.toChars(uni));
                    listener.onTerminalInput(s.getBytes(StandardCharsets.UTF_8));
                    return true;
                }
                return super.onKeyDown(keyCode, event);
            }
        }
    }
}

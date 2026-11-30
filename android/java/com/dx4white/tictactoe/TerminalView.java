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
        textPaint.setTypeface(tfNormal);
        textPaint.setTextSize(textSizePx);
        cellW = Math.max(6f, textPaint.measureText("M"));
        Paint.FontMetrics fm = textPaint.getFontMetrics();
        cellH = Math.max(10f, (float) Math.ceil(fm.descent - fm.ascent + fm.leading));
        baselineOff = -fm.ascent;
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        if (w <= 0 || h <= 0) return;

        // Auto-fit font so the terminal always has at least 54 columns & 20 rows
        // (well above TicTacToe TUI's 46x16 minimum) while staying crisp & readable.
        float targetCols = (w > h) ? 80f : 56f;
        float probeSize = 32f;
        textPaint.setTypeface(tfNormal);
        textPaint.setTextSize(probeSize);
        float probeW = textPaint.measureText("M");
        float padPx = 8f * getResources().getDisplayMetrics().density;
        float availW = Math.max(100f, w - padPx * 2f);
        float availH = Math.max(100f, h - padPx * 2f);

        float idealSize = probeSize * ((availW / targetCols) / probeW);
        float maxSize = 20f * getResources().getDisplayMetrics().scaledDensity;
        float minSize = 9f * getResources().getDisplayMetrics().scaledDensity;
        idealSize = Math.max(minSize, Math.min(maxSize, idealSize));
        configureFont(idealSize);

        // Shrink slightly if rows < 20 (e.g., when soft keyboard is open)
        while ((int) (availH / cellH) < 18 && idealSize > minSize) {
            idealSize -= 1f;
            configureFont(idealSize);
        }

        int cols = Math.max(46, (int) (availW / cellW));
        int rows = Math.max(16, (int) (availH / cellH));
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
        return true;
    }

    @Override
    public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
        outAttrs.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
        outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI | EditorInfo.IME_ACTION_NONE;
        return new BaseInputConnection(this, false) {
            @Override
            public boolean commitText(CharSequence text, int newCursorPosition) {
                if (text != null && text.length() > 0 && listener != null) {
                    listener.onTerminalInput(text.toString().getBytes(StandardCharsets.UTF_8));
                }
                return true;
            }

            @Override
            public boolean deleteSurroundingText(int beforeLength, int afterLength) {
                if (beforeLength > 0 && listener != null) {
                    for (int i = 0; i < beforeLength; i++) {
                        listener.onTerminalInput(new byte[]{0x7F});
                    }
                }
                return true;
            }
        };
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

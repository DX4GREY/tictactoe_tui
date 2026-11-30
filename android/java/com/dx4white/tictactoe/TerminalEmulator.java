package com.dx4white.tictactoe;

import java.util.Arrays;

/**
 * Lightweight, thread-safe xterm-256color ANSI/UTF-8 terminal emulator
 * tailored for flicker-free TUI applications (including DEC 2026 sync output).
 */
public final class TerminalEmulator {
    public static final int ATTR_BOLD      = 1;
    public static final int ATTR_DIM       = 2;
    public static final int ATTR_ITALIC    = 4;
    public static final int ATTR_UNDERLINE = 8;
    public static final int ATTR_REVERSE   = 16;

    public static final int DEFAULT_FG = xterm256(252);
    public static final int DEFAULT_BG = xterm256(234);

    public static final class Snapshot {
        public final int cols;
        public final int rows;
        public final int[] codepoints;
        public final int[] fg;
        public final int[] bg;
        public final byte[] attr;

        Snapshot(int cols, int rows, int[] cp, int[] fg, int[] bg, byte[] attr) {
            this.cols = cols;
            this.rows = rows;
            this.codepoints = cp;
            this.fg = fg;
            this.bg = bg;
            this.attr = attr;
        }
    }

    private int cols;
    private int rows;
    private int[] cp;
    private int[] fg;
    private int[] bg;
    private byte[] attr;

    private int cx = 0;
    private int cy = 0;
    private int curFg = DEFAULT_FG;
    private int curBg = DEFAULT_BG;
    private int curAttr = 0;

    private final StringBuilder escBuf = new StringBuilder();
    private boolean inEsc = false;
    private boolean inCsi = false;
    private boolean syncHold = false;
    private boolean dirty = true;

    public TerminalEmulator(int cols, int rows) {
        resize(cols, rows);
    }

    public static int xterm256(int idx) {
        if (idx < 0) return DEFAULT_FG;
        if (idx < 16) {
            final int[] base16 = {
                0xFF000000, 0xFF800000, 0xFF008000, 0xFF808000,
                0xFF000080, 0xFF800080, 0xFF008080, 0xFFC0C0C0,
                0xFF808080, 0xFFFF0000, 0xFF00FF00, 0xFFFFFF00,
                0xFF0000FF, 0xFFFF00FF, 0xFF00FFFF, 0xFFFFFFFF
            };
            return base16[idx];
        }
        if (idx < 232) {
            int n = idx - 16;
            int b = n % 6;
            int g = (n / 6) % 6;
            int r = n / 36;
            final int[] vals = {0, 95, 135, 175, 215, 255};
            return 0xFF000000 | (vals[r] << 16) | (vals[g] << 8) | vals[b];
        }
        int v = 8 + (idx - 232) * 10;
        return 0xFF000000 | (v << 16) | (v << 8) | v;
    }

    public synchronized void resize(int newCols, int newRows) {
        cols = Math.max(16, newCols);
        rows = Math.max(8, newRows);
        int n = cols * rows;
        cp = new int[n];
        fg = new int[n];
        bg = new int[n];
        attr = new byte[n];
        clearAll();
        cx = 0;
        cy = 0;
        dirty = true;
    }

    public synchronized int getCols() { return cols; }
    public synchronized int getRows() { return rows; }
    public synchronized boolean isSyncHeld() { return syncHold; }

    private void clearAll() {
        Arrays.fill(cp, ' ');
        Arrays.fill(fg, DEFAULT_FG);
        Arrays.fill(bg, DEFAULT_BG);
        Arrays.fill(attr, (byte) 0);
    }

    public synchronized boolean feed(String text) {
        int i = 0;
        int len = text.length();
        while (i < len) {
            int code = text.codePointAt(i);
            i += Character.charCount(code);
            processCodepoint(code);
        }
        if (!syncHold && dirty) {
            dirty = false;
            return true;
        }
        return false;
    }

    private void processCodepoint(int c) {
        if (inEsc) {
            if (!inCsi) {
                if (c == '[') {
                    inCsi = true;
                    escBuf.setLength(0);
                    return;
                }
                // Non-CSI escape: ignore single char
                inEsc = false;
                return;
            }
            if (c >= '@' && c <= '~') {
                handleCsi(escBuf.toString(), (char) c);
                inEsc = false;
                inCsi = false;
                escBuf.setLength(0);
            } else if (escBuf.length() < 64) {
                escBuf.append((char) c);
            } else {
                inEsc = false;
                inCsi = false;
                escBuf.setLength(0);
            }
            return;
        }

        if (c == 0x1B) {
            inEsc = true;
            inCsi = false;
            escBuf.setLength(0);
            return;
        }
        if (c == '\r') {
            cx = 0;
            return;
        }
        if (c == '\n') {
            if (cy < rows - 1) cy++;
            return;
        }
        if (c == '\b') {
            if (cx > 0) cx--;
            return;
        }
        if (c < 0x20 || (c >= 0x7F && c < 0xA0)) return;

        if (cy >= 0 && cy < rows && cx >= 0 && cx < cols) {
            int idx = cy * cols + cx;
            cp[idx] = c;
            fg[idx] = curFg;
            bg[idx] = curBg;
            attr[idx] = (byte) curAttr;
            cx++;
            dirty = true;
        }
    }

    private void handleCsi(String params, char cmd) {
        if (params.startsWith("?")) {
            if (params.equals("?2026")) {
                if (cmd == 'h') syncHold = true;
                else if (cmd == 'l') syncHold = false;
            }
            return;
        }
        switch (cmd) {
            case 'H':
            case 'f': {
                int r = 1, c = 1;
                if (!params.isEmpty()) {
                    String[] parts = params.split(";");
                    if (parts.length >= 1 && !parts[0].isEmpty()) r = parseIntSafe(parts[0], 1);
                    if (parts.length >= 2 && !parts[1].isEmpty()) c = parseIntSafe(parts[1], 1);
                }
                cy = clamp(r - 1, 0, rows - 1);
                cx = clamp(c - 1, 0, cols - 1);
                break;
            }
            case 'J': {
                int mode = params.isEmpty() ? 0 : parseIntSafe(params, 0);
                if (mode == 2 || mode == 3) {
                    clearAll();
                    dirty = true;
                }
                break;
            }
            case 'K': {
                int mode = params.isEmpty() ? 0 : parseIntSafe(params, 0);
                if (mode == 0 && cy >= 0 && cy < rows) {
                    int base = cy * cols;
                    for (int x = Math.max(0, cx); x < cols; x++) {
                        cp[base + x] = ' ';
                        fg[base + x] = DEFAULT_FG;
                        bg[base + x] = DEFAULT_BG;
                        attr[base + x] = 0;
                    }
                    dirty = true;
                }
                break;
            }
            case 'm': {
                applySgr(params);
                break;
            }
            default:
                break;
        }
    }

    private void applySgr(String params) {
        if (params.isEmpty()) {
            resetStyle();
            return;
        }
        String[] parts = params.split(";");
        int i = 0;
        while (i < parts.length) {
            int code = parts[i].isEmpty() ? 0 : parseIntSafe(parts[i], 0);
            if (code == 0) {
                resetStyle();
            } else if (code == 1) {
                curAttr |= ATTR_BOLD;
            } else if (code == 2) {
                curAttr |= ATTR_DIM;
            } else if (code == 3) {
                curAttr |= ATTR_ITALIC;
            } else if (code == 4) {
                curAttr |= ATTR_UNDERLINE;
            } else if (code == 7) {
                curAttr |= ATTR_REVERSE;
            } else if (code == 39) {
                curFg = DEFAULT_FG;
            } else if (code == 49) {
                curBg = DEFAULT_BG;
            } else if (code == 38 && i + 2 < parts.length && parseIntSafe(parts[i + 1], -1) == 5) {
                curFg = xterm256(parseIntSafe(parts[i + 2], 252));
                i += 2;
            } else if (code == 48 && i + 2 < parts.length && parseIntSafe(parts[i + 1], -1) == 5) {
                curBg = xterm256(parseIntSafe(parts[i + 2], 234));
                i += 2;
            }
            i++;
        }
    }

    private void resetStyle() {
        curFg = DEFAULT_FG;
        curBg = DEFAULT_BG;
        curAttr = 0;
    }

    private static int parseIntSafe(String s, int def) {
        try {
            return Integer.parseInt(s);
        } catch (NumberFormatException e) {
            return def;
        }
    }

    private static int clamp(int v, int lo, int hi) {
        return Math.max(lo, Math.min(hi, v));
    }

    public synchronized Snapshot snapshot() {
        return new Snapshot(
            cols, rows,
            Arrays.copyOf(cp, cp.length),
            Arrays.copyOf(fg, fg.length),
            Arrays.copyOf(bg, bg.length),
            Arrays.copyOf(attr, attr.length)
        );
    }
}

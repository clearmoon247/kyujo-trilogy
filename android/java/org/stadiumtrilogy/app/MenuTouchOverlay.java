// SPDX-License-Identifier: GPL-3.0-only
package org.stadiumtrilogy.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.hardware.input.InputManager;
import android.view.HapticFeedbackConstants;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;

/**
 * On-screen controller overlay for the trilogy's Stadium Selection menu on Android.
 * Shown by default when no hardware gamepad is connected (same look and auto-hide
 * behaviour as the games' TouchOverlay). Touches outside the controls pass through
 * to SDL so tapping Game Paks and list items directly keeps working alongside it.
 */
final class MenuTouchOverlay extends View implements InputManager.InputDeviceListener {
    // Bit positions shared with launcher/src/trilogy.h (TRI_TB_*)
    static final int UP = 1 << 0, DOWN = 1 << 1, LEFT = 1 << 2, RIGHT = 1 << 3,
            A = 1 << 4, B = 1 << 5, X = 1 << 6, Y = 1 << 7, START = 1 << 8, MENU = 1 << 9;

    private static final class Btn {
        final int bit;
        final String label;
        final int color;
        float cx, cy, r;
        RectF rect;
        boolean down;

        Btn(int bit, String label, int color) {
            this.bit = bit;
            this.label = label;
            this.color = color;
        }

        boolean hit(float x, float y, float slop) {
            if (rect != null) return x >= rect.left - slop && x <= rect.right + slop && y >= rect.top - slop && y <= rect.bottom + slop;
            float dx = x - cx, dy = y - cy;
            float rr = r + slop;
            return dx * dx + dy * dy <= rr * rr;
        }

        float dist2(float x, float y) {
            float px = rect != null ? rect.centerX() : cx, py = rect != null ? rect.centerY() : cy;
            return (x - px) * (x - px) + (y - py) * (y - py);
        }
    }

    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), line = new Paint(Paint.ANTI_ALIAS_FLAG), text = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Btn bA = new Btn(A, "A", 0xFF3B7BFF), bB = new Btn(B, "B", 0xFF2FBF5B),
            bX = new Btn(X, "PAKS", 0xFFFFD23F), bY = new Btn(Y, "FIND", 0xFFB57CFF),
            bStart = new Btn(START, "START", 0xFFE0443E), bMenu = new Btn(MENU, "MENU", 0xFF8A90A6);
    private final Btn[] buttons = new Btn[] { bA, bB, bX, bY, bStart, bMenu };

    private float padX, padY, padR;
    private int padPointer = -1;
    private int dpadMask;
    private boolean active;
    private boolean gamepadPresent;
    private boolean handlingGesture;
    private int lastMask = -1;
    private final InputManager inputManager;

    MenuTouchOverlay(Context c) {
        super(c);
        setFocusable(false);
        setFocusableInTouchMode(false);
        setWillNotDraw(false);
        text.setTextAlign(Paint.Align.CENTER);
        text.setColor(0xFFFFFFFF);
        line.setStyle(Paint.Style.STROKE);
        inputManager = (InputManager) c.getSystemService(Context.INPUT_SERVICE);
        if (inputManager != null) inputManager.registerInputDeviceListener(this, null);
        gamepadPresent = scanGamepads();
        updateActive();
    }

    private static boolean scanGamepads() {
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice d = InputDevice.getDevice(id);
            if (d == null || d.isVirtual()) continue;
            int s = d.getSources();
            if ((s & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD || (s & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) return true;
        }
        return false;
    }

    @Override public void onInputDeviceAdded(int id) { gamepadPresent = scanGamepads(); updateActive(); }
    @Override public void onInputDeviceRemoved(int id) { gamepadPresent = scanGamepads(); updateActive(); }
    @Override public void onInputDeviceChanged(int id) { gamepadPresent = scanGamepads(); updateActive(); }

    private void updateActive() {
        boolean on = !gamepadPresent;
        if (on == active && getVisibility() == (on ? VISIBLE : GONE)) return;
        active = on;
        post(new Runnable() {
            @Override public void run() {
                setVisibility(active ? VISIBLE : GONE);
                if (!active) clear();
            }
        });
    }

    void release() {
        post(new Runnable() { @Override public void run() { clear(); } });
    }

    void shutdown() {
        if (inputManager != null) inputManager.unregisterInputDeviceListener(this);
        clear();
    }

    private void clear() {
        for (Btn b : buttons) b.down = false;
        padPointer = -1;
        dpadMask = 0;
        handlingGesture = false;
        report();
        invalidate();
    }

    @Override
    protected void onSizeChanged(int w, int h, int ow, int oh) {
        float u = h / 10f;
        float m = u * 0.45f;
        padR = u * 1.85f;
        padX = m + padR + u * 0.25f;
        padY = h - m - padR - u * 0.15f;

        float ar = u * 1.05f;
        bA.cx = w - m - ar - u * 0.15f;
        bA.cy = h - m - ar - u * 0.15f;
        bA.r = ar;
        bB.cx = bA.cx - ar * 2.15f;
        bB.cy = bA.cy - ar * 0.45f;
        bB.r = ar * 0.92f;

        bX.rect = new RectF(w - m - u * 2.4f, m, w - m, m + u * 1.0f);
        bY.rect = new RectF(m, m, m + u * 2.4f, m + u * 1.0f);
        bMenu.rect = new RectF(w / 2f - u * 2.4f, m, w / 2f - u * 0.25f, m + u * 0.92f);
        bStart.rect = new RectF(w / 2f + u * 0.25f, m, w / 2f + u * 2.4f, m + u * 0.92f);
    }

    private boolean inPadArea(float x, float y) {
        float dx = x - padX, dy = y - padY, r = padR * 1.35f;
        return dx * dx + dy * dy <= r * r;
    }

    private int hitButton(float x, float y) {
        int best = -1;
        float bestD = Float.MAX_VALUE;
        float slop = getHeight() / 10f * 0.22f;
        for (int k = 0; k < buttons.length; k++) {
            if (!buttons[k].hit(x, y, slop)) continue;
            float d = buttons[k].dist2(x, y);
            if (d < bestD) { bestD = d; best = k; }
        }
        return best;
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (!active) return false;
        int action = e.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            float x = e.getX(0), y = e.getY(0);
            if (!inPadArea(x, y) && hitButton(x, y) < 0) {
                handlingGesture = false;
                return false;     // pass tap through to the menu canvas underneath
            }
            handlingGesture = true;
        }
        if (!handlingGesture) return false;
        if (action == MotionEvent.ACTION_CANCEL) {
            clear();
            return true;
        }
        int down = action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN ? e.getActionIndex() : -1;
        int up = action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP ? e.getActionIndex() : -1;
        if (action == MotionEvent.ACTION_UP) up = 0;

        if (down >= 0 && padPointer < 0) {
            float x = e.getX(down), y = e.getY(down);
            if (inPadArea(x, y)) padPointer = e.getPointerId(down);
        }
        if (up >= 0 && e.getPointerId(up) == padPointer) padPointer = -1;

        boolean[] pressed = new boolean[buttons.length];
        float px = 0, py = 0;
        boolean havePad = false;
        for (int i = 0; i < e.getPointerCount(); i++) {
            if (i == up) continue;
            float x = e.getX(i), y = e.getY(i);
            if (e.getPointerId(i) == padPointer) {
                px = x; py = y;
                havePad = true;
                continue;
            }
            int best = hitButton(x, y);
            if (best >= 0) pressed[best] = true;
        }
        for (int k = 0; k < buttons.length; k++) {
            if (pressed[k] && !buttons[k].down) performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
            buttons[k].down = pressed[k];
        }
        if (havePad) setDpad(px, py);
        else dpadMask = 0;
        if (action == MotionEvent.ACTION_UP) handlingGesture = false;
        report();
        invalidate();
        return true;
    }

    private void setDpad(float x, float y) {
        float dx = (x - padX) / padR, dy = (y - padY) / padR;
        float len = (float) Math.hypot(dx, dy);
        int prev = dpadMask;
        dpadMask = 0;
        if (len > 0.25f) {
            if (Math.abs(dx) >= Math.abs(dy)) dpadMask = dx > 0 ? RIGHT : LEFT;
            else dpadMask = dy > 0 ? DOWN : UP;
        }
        if (dpadMask != 0 && dpadMask != prev) performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
    }

    private void report() {
        int mask = dpadMask;
        for (Btn b : buttons) if (b.down) mask |= b.bit;
        if (mask == lastMask) return;
        lastMask = mask;
        try {
            TrilogyActivity.nativeTouchMask(mask);
        } catch (UnsatisfiedLinkError e) {
            // library not loaded yet
        }
    }

    @Override
    protected void onDraw(Canvas c) {
        if (!active) return;
        float u = getHeight() / 10f;
        fill.setStyle(Paint.Style.FILL);
        fill.setColor(0x33FFFFFF);
        c.drawCircle(padX, padY, padR, fill);
        line.setStrokeWidth(u * 0.08f);
        line.setColor(0x66FFFFFF);
        c.drawCircle(padX, padY, padR, line);
        drawPadArrow(c, UP, 0, -1);
        drawPadArrow(c, DOWN, 0, 1);
        drawPadArrow(c, LEFT, -1, 0);
        drawPadArrow(c, RIGHT, 1, 0);
        for (Btn b : buttons) drawButton(c, b, u);
    }

    private void drawPadArrow(Canvas c, int bit, int sx, int sy) {
        boolean on = (dpadMask & bit) != 0;
        float r = padR * 0.3f, x = padX + sx * padR * 0.62f, y = padY + sy * padR * 0.62f;
        fill.setColor(on ? 0xCCFFFFFF : 0x55FFFFFF);
        c.drawCircle(x, y, r, fill);
    }

    private void drawButton(Canvas c, Btn b, float u) {
        int alpha = b.down ? 0xE0 : 0x66;
        fill.setStyle(Paint.Style.FILL);
        fill.setColor((alpha << 24) | (b.color & 0xFFFFFF));
        float tx, ty;
        if (b.rect != null) {
            c.drawRoundRect(b.rect, u * 0.3f, u * 0.3f, fill);
            tx = b.rect.centerX();
            ty = b.rect.centerY();
            text.setTextSize(u * 0.48f);
        } else {
            c.drawCircle(b.cx, b.cy, b.r, fill);
            tx = b.cx;
            ty = b.cy;
            text.setTextSize(b.r * 1.05f);
        }
        text.setColor(b.down ? 0xFF000000 : 0xCCFFFFFF);
        c.drawText(b.label, tx, ty - (text.descent() + text.ascent()) / 2f, text);
    }
}

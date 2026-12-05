package org.opentony.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.hardware.input.InputManager;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;

/** A gamepad drawn over the game, laid out as an Xbox pad. Hidden while a real pad is connected. */
public class PadOverlay extends View implements InputManager.InputDeviceListener {
    private static native void nativePad(int buttons, boolean leftTrigger, boolean rightTrigger, int lx, int ly, int rx, int ry);

    // bits as SDL_GamepadButton; the two triggers are above them
    private static final int A = 0, B = 1, X = 2, Y = 3, BACK = 4, START = 6, LB = 9, RB = 10,
            LT = 30, RT = 31;

    private static final class Key {
        final int bit; final String label; final int color;
        float x, y, r;
        Key(int bit, String label, int color) { this.bit = bit; this.label = label; this.color = color; }
    }

    private final Key[] keys = {
        new Key(A, "A", 0xff5dc21e), new Key(B, "B", 0xffe0452c), new Key(X, "X", 0xff2c8fe0), new Key(Y, "Y", 0xffe8b923),
        new Key(LB, "LB", 0xffffffff), new Key(LT, "LT", 0xffffffff), new Key(RB, "RB", 0xffffffff), new Key(RT, "RT", 0xffffffff),
        new Key(BACK, "SELECT", 0xffffffff), new Key(START, "START", 0xffffffff),
    };
    // an analog stick: the finger that starts on it holds it, wherever it slides, until it lifts
    private static final class Stick {
        float x, y, r;
        int finger = -1, vx, vy;   // vx, vy: as SDL's axes, -32767..32767, down is positive

        boolean grab(float tx, float ty) { return Math.hypot(tx - x, ty - y) < r * 1.2f; }

        void move(float tx, float ty) {
            float dx = (tx - x) / (r * .7f), dy = (ty - y) / (r * .7f);   // full before the rim; each axis alone, so a diagonal is both
            boolean rest = Math.hypot(dx, dy) < .2f;
            vx = rest ? 0 : Math.round(Math.max(-1, Math.min(1, dx)) * 32767);
            vy = rest ? 0 : Math.round(Math.max(-1, Math.min(1, dy)) * 32767);
        }

        void release() { finger = -1; vx = vy = 0; }
    }

    private final Stick left = new Stick(), right = new Stick();
    private final Stick[] sticks = { left, right };
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final InputManager input;
    private int state;

    public PadOverlay(Context context) {
        super(context);
        input = (InputManager) context.getSystemService(Context.INPUT_SERVICE);
        input.registerInputDeviceListener(this, null);
        update();
    }

    void close() {
        input.unregisterInputDeviceListener(this);
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldW, int oldH) {
        float u = h / 10f;   // everything scales with the screen's height
        left.x = 2.3f * u; left.y = h - 2.7f * u; left.r = 1.9f * u;
        right.x = w - 6f * u; right.y = h - 1.9f * u; right.r = 1.15f * u;
        float fx = w - 2.5f * u, fy = h - 2.8f * u, d = 1.35f * u;
        place(0, fx, fy + d, .75f * u); place(1, fx + d, fy, .75f * u); place(2, fx - d, fy, .75f * u); place(3, fx, fy - d, .75f * u);
        place(4, 1.3f * u, 3.6f * u, .7f * u); place(5, 1.3f * u, 1.9f * u, .7f * u);
        place(6, w - 1.3f * u, 3.6f * u, .7f * u); place(7, w - 1.3f * u, 1.9f * u, .7f * u);
        place(8, w / 2f - 1.2f * u, h - .8f * u, .55f * u); place(9, w / 2f + 1.2f * u, h - .8f * u, .55f * u);
    }

    private void place(int i, float x, float y, float r) {
        keys[i].x = x; keys[i].y = y; keys[i].r = r;
    }

    @Override
    protected void onDraw(Canvas canvas) {
        for (Stick s : sticks) {
            circle(canvas, s.x, s.y, s.r, 0xffffffff, false);
            float dx = s.vx / 32767f, dy = s.vy / 32767f, over = Math.max(1, (float) Math.hypot(dx, dy));
            circle(canvas, s.x + dx / over * s.r * .6f, s.y + dy / over * s.r * .6f, s.r * .45f, 0xffffffff, s.finger >= 0);
        }
        for (Key k : keys) {
            circle(canvas, k.x, k.y, k.r, k.color, held(k.bit));
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(k.color);
            paint.setAlpha(190);
            paint.setTextAlign(Paint.Align.CENTER);
            paint.setTextSize(k.label.length() > 2 ? k.r * .55f : k.r * .9f);
            canvas.drawText(k.label, k.x, k.y - (paint.ascent() + paint.descent()) / 2, paint);
        }
    }

    private boolean held(int bit) {
        return (state & (1 << bit)) != 0;
    }

    private void circle(Canvas canvas, float x, float y, float r, int color, boolean pressed) {
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(pressed ? color : 0xff000000);
        paint.setAlpha(pressed ? 110 : 45);
        canvas.drawCircle(x, y, r, paint);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(r > 100 ? 4 : 3);
        paint.setColor(color);
        paint.setAlpha(120);
        canvas.drawCircle(x, y, r, paint);
    }

    // the buttons are what the fingers now down are on, so sliding from a button to another works; a stick keeps its finger
    @Override
    public boolean onTouchEvent(MotionEvent e) {
        int action = e.getActionMasked(), index = e.getActionIndex();
        boolean over = action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL;
        if (action == MotionEvent.ACTION_DOWN) {   // a new gesture: a finger whose lift never arrived must not keep a stick
            left.release();
            right.release();
        }
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            for (Stick s : sticks)
                if (s.finger < 0 && s.grab(e.getX(index), e.getY(index))) {
                    s.finger = e.getPointerId(index);
                    break;
                }
        }
        for (Stick s : sticks) {
            int at = s.finger < 0 ? -1 : e.findPointerIndex(s.finger);
            if (over || at < 0 || (action == MotionEvent.ACTION_POINTER_UP && at == index)) s.release();
            else s.move(e.getX(at), e.getY(at));
        }
        int now = 0;
        for (int i = 0; !over && i < e.getPointerCount(); i++) {
            int id = e.getPointerId(i);
            if (id == left.finger || id == right.finger || (action == MotionEvent.ACTION_POINTER_UP && i == index)) continue;
            now |= under(e.getX(i), e.getY(i));
        }
        state = now;
        send();
        invalidate();
        return true;
    }

    private int under(float x, float y) {
        for (Key k : keys)
            if (Math.hypot(x - k.x, y - k.y) < k.r * 1.2f) return 1 << k.bit;
        return 0;
    }

    private void send() {
        nativePad(state & 0x7fff, held(LT), held(RT), left.vx, left.vy, right.vx, right.vy);
    }

    private static boolean realPad() {
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice d = InputDevice.getDevice(id);
            if (d != null && !d.isVirtual() && (d.getSources() & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
                    && (d.getSources() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) return true;
        }
        return false;
    }

    private void update() {
        boolean real = realPad();
        if (real && (state != 0 || left.finger >= 0 || right.finger >= 0)) {   // hidden with a finger on it: let go
            state = 0;
            left.release();
            right.release();
            send();
        }
        setVisibility(real ? GONE : VISIBLE);
    }

    @Override public void onInputDeviceAdded(int id) { update(); }
    @Override public void onInputDeviceRemoved(int id) { update(); }
    @Override public void onInputDeviceChanged(int id) { update(); }
}

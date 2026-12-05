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
    private static native void nativePad(int buttons, boolean leftTrigger, boolean rightTrigger);

    // bits as SDL_GamepadButton; the two triggers are above them
    private static final int A = 0, B = 1, X = 2, Y = 3, BACK = 4, START = 6, LB = 9, RB = 10,
            UP = 11, DOWN = 12, LEFT = 13, RIGHT = 14, LT = 30, RT = 31;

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
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final InputManager input;
    private float padX, padY, padR;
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
        padX = 2.3f * u; padY = h - 2.7f * u; padR = 1.9f * u;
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
        circle(canvas, padX, padY, padR, 0xffffffff, false);
        int[] bits = { UP, DOWN, LEFT, RIGHT };
        float[][] at = { { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } };
        for (int i = 0; i < 4; i++)
            circle(canvas, padX + at[i][0] * padR * .62f, padY + at[i][1] * padR * .62f, padR * .27f, 0xffffffff, held(bits[i]));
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

    // the state is what the fingers now down are on, so sliding from a button to another works
    @Override
    public boolean onTouchEvent(MotionEvent e) {
        int now = 0, action = e.getActionMasked();
        if (action != MotionEvent.ACTION_UP && action != MotionEvent.ACTION_CANCEL) {
            for (int i = 0; i < e.getPointerCount(); i++) {
                if (action == MotionEvent.ACTION_POINTER_UP && i == e.getActionIndex()) continue;
                now |= under(e.getX(i), e.getY(i));
            }
        }
        if (now != state) {
            state = now;
            send();
            invalidate();
        }
        return true;
    }

    private int under(float x, float y) {
        float dx = x - padX, dy = y - padY, far = (float) Math.hypot(dx, dy);
        if (far < padR * 1.35f) {   // eight ways: a direction counts within 67.5 degrees of it
            if (far < padR * .15f) return 0;
            int bits = 0;
            if (dy < -.38f * far) bits |= 1 << UP;
            if (dy > .38f * far) bits |= 1 << DOWN;
            if (dx < -.38f * far) bits |= 1 << LEFT;
            if (dx > .38f * far) bits |= 1 << RIGHT;
            return bits;
        }
        for (Key k : keys)
            if (Math.hypot(x - k.x, y - k.y) < k.r * 1.2f) return 1 << k.bit;
        return 0;
    }

    private void send() {
        nativePad(state & 0x7fff, held(LT), held(RT));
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
        if (real && state != 0) {   // hidden with a finger on it: let go
            state = 0;
            send();
        }
        setVisibility(real ? GONE : VISIBLE);
    }

    @Override public void onInputDeviceAdded(int id) { update(); }
    @Override public void onInputDeviceRemoved(int id) { update(); }
    @Override public void onInputDeviceChanged(int id) { update(); }
}

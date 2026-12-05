package com.racas.black;

import android.content.Context;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.os.Handler;
import android.os.Looper;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.TextView;

// The touch controls' layout editor's bar, the phone's own views rather than ImGui's: Reset, - and + for the control
// picked, Hide or Show, Cancel, Done, and what to do under them. The controls themselves are still drawn and dragged
// by native/touch.cpp over the game; this view covers only its own strip, every other touch goes on to the game's
// surface. What it shows (the control picked) is read a few times a second through native/menu_bridge.cpp.
final class LayoutBar extends LinearLayout {

    // touch.cpp's EditAction
    private static final int RESET = 0, SMALLER = 1, BIGGER = 2, HIDE = 3, CANCEL = 4, DONE = 5;
    private static final long REFRESH_MS = 200;

    private static native void nativeAction(int action);
    private static native String[] nativeState();

    private final Handler handler = new Handler(Looper.getMainLooper());
    private final TextView smaller, bigger, hide, picked;
    private boolean shown;

    private final Runnable refresher = new Runnable() {
        @Override
        public void run() {
            if (!shown) return;
            refresh();
            handler.postDelayed(this, REFRESH_MS);
        }
    };

    LayoutBar(Context c) {
        super(c);
        setOrientation(VERTICAL);
        setGravity(Gravity.CENTER_HORIZONTAL);
        setVisibility(GONE);

        LinearLayout row = new LinearLayout(c);
        row.setOrientation(HORIZONTAL);
        // by their boxes, not their text: - and + are bigger letters, which pushed the rest down and out of the row
        row.setBaselineAligned(false);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(6), dp(6), dp(6), dp(6));
        row.setBackground(box(ModMenu.BG, ModMenu.BORDER));
        row.setClickable(true);  // a tap between its buttons is the bar's, not a control's
        row.addView(button(ui("RESET"), RESET, false), params(72));
        smaller = button("−", SMALLER, false);
        bigger = button("+", BIGGER, false);
        smaller.setTextSize(TypedValue.COMPLEX_UNIT_SP, 18);
        bigger.setTextSize(TypedValue.COMPLEX_UNIT_SP, 18);
        row.addView(smaller, params(40));
        row.addView(bigger, params(40));
        hide = button(ui("HIDE"), HIDE, false);
        row.addView(hide, params(72));
        row.addView(button(ui("CANCEL"), CANCEL, false), params(72));
        row.addView(button(ui("DONE"), DONE, true), params(72));
        addView(row, new LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        picked = text("", 12, ModMenu.HEADING);
        picked.setShadowLayer(4, 0, 0, 0xFF000000);
        picked.setPadding(0, dp(4), 0, 0);
        addView(picked);
        TextView hint = text(ui("DRAG TO MOVE, PINCH OR - + TO RESIZE") + "\n" + ui("TAP A CONTROL, THEN HIDE OR SHOW"),
                11, ModMenu.TEXT);
        hint.setGravity(Gravity.CENTER);
        hint.setShadowLayer(4, 0, 0, 0xFF000000);
        addView(hint);
    }

    // from native code by way of the activity, on the UI thread: touch.cpp holds its lock then, so nothing here calls
    // back into it before the post
    void show() {
        shown = true;
        setVisibility(VISIBLE);
        bringToFront();
        handler.removeCallbacks(refresher);
        handler.post(refresher);
    }

    void hide() {
        shown = false;
        handler.removeCallbacks(refresher);
        setVisibility(GONE);
    }

    private void refresh() {
        String[] s = nativeState();
        if (s == null || s.length < 3) {
            hide();
            return;
        }
        boolean any = !s[0].isEmpty(), hideable = "1".equals(s[1]), hidden = "1".equals(s[2]);
        picked.setText(any ? s[0] : "");
        picked.setVisibility(any ? VISIBLE : INVISIBLE);
        smaller.setAlpha(any ? 1f : 0.35f);
        bigger.setAlpha(any ? 1f : 0.35f);
        hide.setAlpha(hideable ? 1f : 0.35f);
        hide.setText(ui(hidden ? "SHOW" : "HIDE"));
    }

    private TextView button(String label, int action, boolean primary) {
        TextView t = text(label, 12, ModMenu.TEXT);
        t.setGravity(Gravity.CENTER);
        t.setIncludeFontPadding(false);
        t.setPadding(0, 0, 0, 0);
        StateListDrawable d = new StateListDrawable();
        d.addState(new int[] {android.R.attr.state_pressed}, box(ModMenu.PRESSED, primary ? 0 : ModMenu.BORDER));
        d.addState(new int[0], box(primary ? ModMenu.HIGHLIGHT : ModMenu.BUTTON, 0));
        t.setBackground(d);
        if (primary) t.setTextColor(ModMenu.HEADING);
        t.setClickable(true);
        t.setOnClickListener(v -> {
            nativeAction(action);
            if (shown) refresh();
        });
        return t;
    }

    private LinearLayout.LayoutParams params(int widthDp) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(dp(widthDp), dp(34));
        lp.leftMargin = lp.rightMargin = dp(2);
        return lp;
    }

    private static String ui(String s) {
        return ModMenu.nativeUi(s, true);
    }

    private TextView text(String s, float sp, int color) {
        TextView t = new TextView(getContext());
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(color);
        return t;
    }

    private GradientDrawable box(int fill, int border) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(fill);
        if (border != 0) d.setStroke(dp(1), border);
        return d;
    }

    private int dp(float v) {
        return (int) (v * getResources().getDisplayMetrics().density + 0.5f);
    }
}

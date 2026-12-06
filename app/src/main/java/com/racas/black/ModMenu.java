package com.racas.black;

import android.app.Activity;
import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.os.Handler;
import android.os.Looper;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

// The mod menu (the touch controls' gear, F10), drawn by Android rather than by ImGui: Android's own scrolling,
// fling and press handling instead of an emulated mouse. It is a view in the activity's layout over the game's
// surface, not a dialog, so the game window never loses the focus and SDL never pauses the game behind it. The rows
// are src/common/menu.cpp's, through native/menu_bridge.cpp: read when a page opens, a step sent per tap, the page
// read again twice a second for what changes on its own (the weapons, the dynamic resolution). A controller's D-pad
// or a keyboard's arrows move through it and step the row they are on.
final class ModMenu extends FrameLayout {

    // the cover art's brass on black
    static final int BG = 0xF0090806;
    static final int BORDER = 0x55B8944D;
    static final int TEXT = 0xFFE6E0D6;
    static final int HIGHLIGHT = 0xFF4D3B1A;
    static final int HEADING = 0xFFDBB057;
    static final int DIM = 0xFF9E9480;
    static final int WELL = 0xFF1F1A12;
    static final int BUTTON = 0xFF2B2414;
    static final int PRESSED = 0xFF664F24;
    static final int LINE = 0x59DBB057;

    private static final long REFRESH_MS = 500;
    private static final long REPEAT_DELAY_MS = 400, REPEAT_MS = 90;

    // native/menu_bridge.cpp
    private static native String[] nativeTabs();
    private static native String[] nativeRows(int tab);
    private static native String[] nativeStep(int tab, int index, int step);
    private static native boolean nativeRestorable(int tab);
    private static native void nativeDefaults(int tab);
    static native String nativeUi(String text, boolean caps);  // LayoutBar.java too
    private static native void nativeClose();
    private static native String[] nativeWeapons();
    private static native void nativeWeaponAction(int what, int arg);

    // menu_bridge.cpp's kTabs: CHEATS, WEAPONS, TOUCH, GRAPHICS, GENERAL, EFFECTS
    private static final int CHEATS_TAB = 0;
    private static final int WEAPONS_TAB = 1;
    private static final int GENERAL_TAB = 4;

    private final Handler handler = new Handler(Looper.getMainLooper());
    private final LinearLayout panel;
    private final LinearLayout tabBar;
    private final ScrollView scroll;
    private final LinearLayout page;
    private final TextView defaults;
    private TextView[] tabs = new TextView[0];
    private int tab = CHEATS_TAB;
    private boolean open;

    // each tab's scroll where it was last left, opened again there and not at the top; kept in the app's
    // preferences, so a restart keeps them too
    private static final String PREFS = "mod_menu";
    private final SharedPreferences prefs;
    private final int[] scrollAt = new int[8];

    // the page's value rows as built, to write new values into without building them again
    private String[] rows = new String[0];
    private final List<RowViews> rowViews = new ArrayList<>();
    private LinearLayout weaponBox;
    private String weaponShape = "";  // what the weapons' buttons were built from

    // what a controller or keyboard moves through, in page order
    private final List<Stop> stops = new ArrayList<>();
    private int focus = -1;

    interface Step {
        void by(int delta);
    }

    // a stop: its view, what left and right do, what A does
    private static final class Stop {
        final View view;
        final Step step;  // null: left and right move between stops as up and down do
        final Runnable press;

        Stop(View view, Step step, Runnable press) {
            this.view = view;
            this.step = step;
            this.press = press;
        }
    }

    private static final class RowViews {
        int index;
        String kind;
        View row;
        TextView value;
    }

    private final Runnable refresher = new Runnable() {
        @Override
        public void run() {
            if (!open) return;
            refresh();
            handler.postDelayed(this, REFRESH_MS);
        }
    };

    ModMenu(Context c) {
        super(c);
        setBackgroundColor(0x99000000);
        setClickable(true);  // every touch is the menu's: none reaches the game's surface beneath
        setVisibility(GONE);
        // the menu keeps its own focus (stops): Android's would move to a button and scroll the page to it
        setDescendantFocusability(FOCUS_BLOCK_DESCENDANTS);
        setFocusable(false);
        prefs = c.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        for (int i = 0; i < scrollAt.length; i++) scrollAt[i] = prefs.getInt("scroll_" + i, 0);

        panel = new LinearLayout(c);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setBackground(box(BG, BORDER, 1));
        panel.setPadding(dp(10), dp(6), dp(10), dp(6));
        panel.setClickable(true);  // a tap on the panel's own background is not one beside it

        tabBar = new LinearLayout(c);
        tabBar.setOrientation(LinearLayout.HORIZONTAL);
        panel.addView(tabBar, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(30)));
        panel.addView(line());

        page = new LinearLayout(c);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setPadding(0, 0, dp(6), dp(6));
        scroll = new ScrollView(c);
        scroll.setVerticalScrollBarEnabled(true);
        scroll.setScrollbarFadingEnabled(false);
        scroll.addView(page);
        panel.addView(scroll, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));
        panel.addView(line());

        LinearLayout footer = new LinearLayout(c);
        footer.setOrientation(LinearLayout.HORIZONTAL);
        footer.setGravity(Gravity.CENTER_VERTICAL | Gravity.END);
        defaults = button(nativeUi("Defaults", false), () -> {
            nativeDefaults(tab);
            buildPage();
        });
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(dp(84), dp(30));
        lp.leftMargin = dp(6);
        footer.addView(defaults, lp);
        TextView close = button(nativeUi("Back", false), ModMenu::nativeClose);
        footer.addView(close, new LinearLayout.LayoutParams(lp));
        panel.addView(footer, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));

        addView(panel, new LayoutParams(0, 0, Gravity.CENTER));
    }

    boolean isOpen() {
        return open;
    }

    void open() {
        if (open) return;
        open = true;
        if (tabs.length == 0) buildTabs();
        setVisibility(VISIBLE);
        bringToFront();
        buildPage();
        restoreScroll();
        handler.postDelayed(refresher, REFRESH_MS);
    }

    void close() {
        if (!open) return;
        saveScroll();
        open = false;
        handler.removeCallbacks(refresher);
        stopRepeat();
        setVisibility(GONE);
    }

    // a fixed share of the screen, the rows scrolling inside it
    @Override
    protected void onMeasure(int widthSpec, int heightSpec) {
        int w = MeasureSpec.getSize(widthSpec), h = MeasureSpec.getSize(heightSpec);
        LayoutParams lp = (LayoutParams) panel.getLayoutParams();
        lp.width = Math.min((int) (w * 0.6f), dp(560));
        lp.height = (int) (h * 0.86f);
        super.onMeasure(widthSpec, heightSpec);
    }

    // a tap beside the panel closes it, as the gear did; the press must start and end there
    private boolean downOutside;

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                downOutside = true;
                return true;
            case MotionEvent.ACTION_UP:
                if (downOutside) nativeClose();
                downOutside = false;
                return true;
            case MotionEvent.ACTION_CANCEL:
                downOutside = false;
                return true;
            default:
                return true;
        }
    }

    // ---------------------------------------------------------------- keys

    // from the activity while the menu is up; true when the menu took it. Only presses are taken: the releases go on
    // to SDL, which then never holds a key the menu kept from it
    boolean onKey(KeyEvent e) {
        int code = e.getKeyCode();
        if (e.getAction() != KeyEvent.ACTION_DOWN) return false;
        switch (code) {
            case KeyEvent.KEYCODE_BACK:
            case KeyEvent.KEYCODE_ESCAPE:
            case KeyEvent.KEYCODE_F10:
            case KeyEvent.KEYCODE_BUTTON_B:
            case KeyEvent.KEYCODE_BUTTON_START:
                if (e.getRepeatCount() == 0) nativeClose();
                return true;
            case KeyEvent.KEYCODE_BUTTON_L1:
                selectTab((tab + tabs.length - 1) % Math.max(tabs.length, 1));
                return true;
            case KeyEvent.KEYCODE_BUTTON_R1:
            case KeyEvent.KEYCODE_TAB:
                selectTab((tab + 1) % Math.max(tabs.length, 1));
                return true;
            case KeyEvent.KEYCODE_DPAD_UP:
                moveFocus(-1);
                return true;
            case KeyEvent.KEYCODE_DPAD_DOWN:
                moveFocus(1);
                return true;
            case KeyEvent.KEYCODE_DPAD_LEFT:
            case KeyEvent.KEYCODE_DPAD_RIGHT: {
                int d = code == KeyEvent.KEYCODE_DPAD_LEFT ? -1 : 1;
                Stop s = focused();
                if (s != null && s.step != null) s.step.by(d);
                else moveFocus(d);
                return true;
            }
            case KeyEvent.KEYCODE_BUTTON_A:
            case KeyEvent.KEYCODE_ENTER:
            case KeyEvent.KEYCODE_DPAD_CENTER:
            case KeyEvent.KEYCODE_SPACE: {
                Stop s = focused();
                if (s == null) moveFocus(1);
                else if (s.press != null) s.press.run();
                else if (s.step != null) s.step.by(1);
                return true;
            }
            default:
                return false;
        }
    }

    private Stop focused() {
        return focus >= 0 && focus < stops.size() ? stops.get(focus) : null;
    }

    private void moveFocus(int d) {
        if (stops.isEmpty()) return;
        int next = focus < 0 ? (d > 0 ? 0 : stops.size() - 1) : Math.max(0, Math.min(stops.size() - 1, focus + d));
        setFocus(next);
    }

    private void setFocus(int at) {
        Stop was = focused();
        if (was != null) was.view.setForeground(null);
        focus = at;
        Stop s = focused();
        if (s == null) return;
        s.view.setForeground(box(0, HEADING, 1));
        // into view, with a row's margin around it
        int top = 0;
        for (View v = s.view; v != null && v != page; v = (View) v.getParent()) top += v.getTop();
        int bottom = top + s.view.getHeight(), margin = dp(24);
        if (top - margin < scroll.getScrollY()) scroll.smoothScrollTo(0, Math.max(0, top - margin));
        else if (bottom + margin > scroll.getScrollY() + scroll.getHeight())
            scroll.smoothScrollTo(0, bottom + margin - scroll.getHeight());
    }

    // ---------------------------------------------------------------- tabs and pages

    private void buildTabs() {
        String[] names = nativeTabs();
        if (names == null) names = new String[0];
        tabBar.removeAllViews();
        tabs = new TextView[names.length];
        for (int i = 0; i < names.length; i++) {
            final int at = i;
            tabs[i] = button(names[i], () -> selectTab(at));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f);
            if (i > 0) lp.leftMargin = dp(4);
            tabBar.addView(tabs[i], lp);
        }
    }

    private void selectTab(int at) {
        if (at == tab || at < 0 || at >= tabs.length) return;
        saveScroll();
        tab = at;
        focus = -1;
        buildPage();
        restoreScroll();
    }

    // where this tab was scrolled to, for the next time it is shown
    private void saveScroll() {
        if (tab < 0 || tab >= scrollAt.length) return;
        scrollAt[tab] = scroll.getScrollY();
        prefs.edit().putInt("scroll_" + tab, scrollAt[tab]).apply();
    }

    // the tab back where it was left. The page is laid out only after this frame, and a ScrollView not yet measured
    // clamps any place to its top, so the place is set again once it is
    private void restoreScroll() {
        int y = tab >= 0 && tab < scrollAt.length ? scrollAt[tab] : 0;
        scroll.fling(0);
        scroll.scrollTo(0, y);
        scroll.post(() -> scroll.post(() -> scroll.scrollTo(0, y)));
    }

    private void buildPage() {
        stopRepeat();
        for (int i = 0; i < tabs.length; i++) {
            boolean on = i == tab;
            tabs[i].setBackground(box(on ? HIGHLIGHT : BUTTON, 0, 0));
            tabs[i].setTextColor(on ? HEADING : TEXT);
        }
        int keep = focus;
        page.removeAllViews();
        rowViews.clear();
        stops.clear();
        focus = -1;
        weaponBox = null;
        weaponShape = "";

        rows = nativeRows(tab);
        if (rows == null) rows = new String[0];
        for (int i = 0; i + 2 < rows.length; i += 3) {
            String kind = rows[i];
            if (kind.startsWith("H")) heading(page, rows[i + 1]);
            else valueRow(i / 3, kind, rows[i + 1], rows[i + 2]);
        }
        if (tab == WEAPONS_TAB) {
            weaponBox = new LinearLayout(getContext());
            weaponBox.setOrientation(LinearLayout.VERTICAL);
            page.addView(weaponBox);
            buildWeapons(nativeWeapons());
        }
        if (tab == GENERAL_TAB && getContext() instanceof Activity) backupRow((Activity) getContext());
        defaults.setVisibility(nativeRestorable(tab) ? VISIBLE : GONE);
        if (keep >= 0 && !stops.isEmpty()) setFocus(Math.min(keep, stops.size() - 1));
    }

    // the page's values as they are now; built again only when a row came or went
    private void refresh() {
        String[] now = nativeRows(tab);
        if (now != null) apply(now);
        if (weaponBox == null) return;
        String[] w = nativeWeapons();
        if (w == null) return;
        if (!shapeOf(w).equals(weaponShape)) buildPage();
    }

    private void apply(String[] now) {
        if (now.length != rows.length) {
            buildPage();
            return;
        }
        for (int i = 0; i < now.length; i += 3) {
            if (!now[i].equals(rows[i]) && (now[i].startsWith("H") || rows[i].startsWith("H"))) {
                buildPage();
                return;
            }
        }
        rows = now;
        for (RowViews r : rowViews) {
            String kind = rows[r.index * 3], value = rows[r.index * 3 + 2];
            r.kind = kind;
            if (r.value != null) paintValue(r.value, value, kind);
            r.row.setAlpha(kind.indexOf('d') >= 0 ? 0.4f : 1f);
        }
    }

    // ---------------------------------------------------------------- rows

    private void heading(LinearLayout box, String title) {
        TextView t = text(title, 11, HEADING);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        t.setPadding(dp(2), dp(8), 0, dp(2));
        box.addView(t);
        View rule = new View(getContext());
        rule.setBackgroundColor(LINE);
        box.addView(rule, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 1));
    }

    private static boolean isToggle(String value) {
        return "ON".equals(value) || "OFF".equals(value);
    }

    // label left, the value right: ON / OFF a switch the whole row flips, OPEN a button, the rest < value >
    private void valueRow(int index, String kind, String label, String value) {
        RowViews r = new RowViews();
        r.index = index;
        r.kind = kind;
        LinearLayout row = new LinearLayout(getContext());
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(4), dp(2), 0, dp(2));
        r.row = row;
        row.addView(text(label, 12, TEXT), new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        Step step = d -> stepRow(r, d);
        LinearLayout.LayoutParams control = new LinearLayout.LayoutParams(0, dp(30), 0.95f);
        if (kind.indexOf('t') >= 0) {
            // text alone: nothing to press or step
            r.value = text(value, 12, DIM);
            r.value.setGravity(Gravity.CENTER_VERTICAL | Gravity.END);
            r.value.setPadding(0, dp(6), dp(8), dp(6));
            row.addView(r.value, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 0.95f));
        } else if (kind.indexOf('o') >= 0) {
            r.value = button(value, () -> step.by(1));
            row.addView(r.value, control);
            stops.add(new Stop(row, null, () -> step.by(1)));
        } else if (isToggle(value)) {
            r.value = text(value, 12, TEXT);
            r.value.setGravity(Gravity.CENTER);
            row.addView(r.value, control);
            pressable(row, () -> step.by(1));
            stops.add(new Stop(row, step, () -> step.by(1)));
        } else {
            LinearLayout box = new LinearLayout(getContext());
            box.setOrientation(LinearLayout.HORIZONTAL);
            box.setBaselineAligned(false);
            TextView down = arrow("‹", () -> step.by(-1));
            TextView up = arrow("›", () -> step.by(1));
            r.value = text(value, 12, TEXT);
            r.value.setGravity(Gravity.CENTER);
            r.value.setSingleLine(true);
            r.value.setBackground(box(WELL, 0, 0));
            LinearLayout.LayoutParams a = new LinearLayout.LayoutParams(dp(32), ViewGroup.LayoutParams.MATCH_PARENT);
            LinearLayout.LayoutParams m = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f);
            m.leftMargin = m.rightMargin = dp(3);
            box.addView(down, a);
            box.addView(r.value, m);
            box.addView(up, new LinearLayout.LayoutParams(a));
            // a tap on the value steps it on, as the right arrow does
            pressable(r.value, () -> step.by(1));
            row.addView(box, control);
            stops.add(new Stop(row, step, () -> step.by(1)));
        }
        paintValue(r.value, value, kind);
        row.setAlpha(kind.indexOf('d') >= 0 ? 0.4f : 1f);
        rowViews.add(r);
        page.addView(row, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
    }

    private void stepRow(RowViews r, int d) {
        if (!open || r.kind.indexOf('d') >= 0) return;
        String[] now = nativeStep(tab, r.index, d);
        if (now != null && open) apply(now);
    }

    private void paintValue(TextView v, String value, String kind) {
        v.setText(value);
        if (kind.indexOf('o') >= 0) return;
        if (isToggle(value)) {
            boolean on = "ON".equals(value);
            v.setBackground(box(on ? HIGHLIGHT : WELL, 0, 0));
            v.setTextColor(on ? HEADING : DIM);
        }
    }

    // the settings to a zip and back (SettingsBackup), two buttons at the end of the general tab
    private void backupRow(Activity activity) {
        heading(page, nativeUi("SETTINGS BACKUP", true));
        LinearLayout line = new LinearLayout(getContext());
        line.setOrientation(LinearLayout.HORIZONTAL);
        line.setBaselineAligned(false);
        line.setGravity(Gravity.CENTER_VERTICAL);
        Runnable save = () -> SettingsBackup.backup(activity);
        Runnable load = () -> SettingsBackup.restore(activity);
        TextView backup = button(nativeUi("BACK UP SETTINGS", true), save);
        TextView restore = button(nativeUi("RESTORE SETTINGS", true), load);
        LinearLayout.LayoutParams half = new LinearLayout.LayoutParams(0, dp(30), 1f);
        half.rightMargin = dp(4);
        line.addView(backup, half);
        line.addView(restore, new LinearLayout.LayoutParams(0, dp(30), 1f));
        LinearLayout.LayoutParams llp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        llp.topMargin = dp(4);
        page.addView(line, llp);
        stops.add(new Stop(backup, null, save));
        stops.add(new Stop(restore, null, load));
    }

    // ---------------------------------------------------------------- weapons

    // everything the buttons are built from; the status line changes without them
    private static String shapeOf(String[] w) {
        if (w.length < 2) return "";
        return w[0] + "\u001f" + String.join("\u001f", Arrays.copyOfRange(w, 2, w.length));
    }

    // menu_bridge.cpp Weapons: [0] in a level, [1] the last give's status, then label, type, held a weapon. A weapon
    // given takes the place of the one in hand
    private void buildWeapons(String[] w) {
        if (weaponBox == null || w == null || w.length < 2) return;
        weaponShape = shapeOf(w);
        heading(weaponBox, nativeUi("GIVE A WEAPON", true));
        if (!"1".equals(w[0])) {
            // out of a level: only what to do, in the middle of the page
            TextView t = text(nativeUi("START A LEVEL TO GIVE WEAPONS", true), 13, DIM);
            t.setGravity(Gravity.CENTER);
            t.setPadding(dp(8), dp(48), dp(8), dp(48));
            weaponBox.addView(t, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT));
            return;
        }
        final int columns = 3;
        LinearLayout line = null;
        int count = 0;
        for (int i = 2; i + 2 < w.length; i += 3, count++) {
            if (count % columns == 0) {
                line = new LinearLayout(getContext());
                line.setOrientation(LinearLayout.HORIZONTAL);
                line.setBaselineAligned(false);
                LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                        dp(30));
                lp.topMargin = dp(4);
                weaponBox.addView(line, lp);
            }
            final int type = parse(w[i + 1], -1);
            Runnable give = () -> weapon(0, type);
            TextView b = button(w[i], give);
            b.setMaxLines(2);
            b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10);
            tint(b, false);  // no mark for the guns held
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f);
            if (count % columns != 0) lp.leftMargin = dp(4);
            line.addView(b, lp);
            stops.add(new Stop(b, null, give));
        }
        // the last line's gaps keep the columns' width
        for (int i = count; line != null && i % columns != 0; i++) {
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f);
            lp.leftMargin = dp(4);
            line.addView(new View(getContext()), lp);
        }

        heading(weaponBox, nativeUi("SUPPLIES", true));
        LinearLayout supplies = new LinearLayout(getContext());
        supplies.setOrientation(LinearLayout.HORIZONTAL);
        supplies.setBaselineAligned(false);
        supplies.setGravity(Gravity.CENTER_VERTICAL);
        Runnable fillAmmo = () -> weapon(1, 0), fillMedkits = () -> weapon(2, 0), suppress = () -> weapon(3, 0);
        TextView ammo = button(nativeUi("FILL AMMUNITION", true), fillAmmo);
        TextView meds = button(nativeUi("FILL MEDKITS", true), fillMedkits);
        TextView supp = button(nativeUi("TOGGLE SUPPRESSOR", true), suppress);
        for (TextView b : new TextView[] {ammo, meds, supp}) {
            b.setMaxLines(2);
            b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10);
        }
        LinearLayout.LayoutParams third = new LinearLayout.LayoutParams(0, dp(30), 1f);
        third.rightMargin = dp(4);
        supplies.addView(ammo, third);
        supplies.addView(meds, new LinearLayout.LayoutParams(third));
        supplies.addView(supp, new LinearLayout.LayoutParams(0, dp(30), 1f));
        LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        slp.topMargin = dp(4);
        weaponBox.addView(supplies, slp);
        stops.add(new Stop(ammo, null, fillAmmo));
        stops.add(new Stop(meds, null, fillMedkits));
        stops.add(new Stop(supp, null, suppress));
    }

    private void weapon(int what, int arg) {
        if (!open) return;
        nativeWeaponAction(what, arg);
        // the game acts on its next tick: the held weapons and the status follow at the next refresh
        handler.postDelayed(() -> {
            if (open) refresh();
        }, 150);
    }

    private void tint(TextView b, boolean lit) {
        b.setTextColor(lit ? HEADING : TEXT);
        if (lit) b.setBackground(pressedStates(HIGHLIGHT));
    }

    private static int parse(String s, int fallback) {
        try {
            return Integer.parseInt(s);
        } catch (NumberFormatException e) {
            return fallback;
        }
    }

    // ---------------------------------------------------------------- pressing

    // acts when the finger lifts on it; a press the scroll took (a swipe through the list) does nothing
    private void pressable(View v, Runnable action) {
        v.setClickable(true);
        v.setOnClickListener(x -> action.run());
    }

    // an arrow: a tap steps once; held, it steps on and on
    private Runnable repeat;
    private View repeating;

    private TextView arrow(String glyph, Runnable action) {
        TextView t = text(glyph, 18, TEXT);
        t.setGravity(Gravity.CENTER);
        t.setBackground(pressedStates(BUTTON));
        t.setClickable(true);
        final boolean[] repeated = {false};
        t.setOnTouchListener((v, e) -> {
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    v.setPressed(true);
                    repeated[0] = false;
                    stopRepeat();
                    repeating = v;
                    repeat = new Runnable() {
                        @Override
                        public void run() {
                            if (!open || repeating != v) return;
                            if (!repeated[0]) v.getParent().requestDisallowInterceptTouchEvent(true);
                            repeated[0] = true;
                            action.run();
                            handler.postDelayed(this, REPEAT_MS);
                        }
                    };
                    handler.postDelayed(repeat, REPEAT_DELAY_MS);
                    return true;
                case MotionEvent.ACTION_UP: {
                    boolean inside = e.getX() >= 0 && e.getY() >= 0 && e.getX() <= v.getWidth()
                            && e.getY() <= v.getHeight();
                    stopRepeat();
                    v.setPressed(false);
                    if (!repeated[0] && inside) action.run();
                    return true;
                }
                case MotionEvent.ACTION_CANCEL:
                    stopRepeat();
                    v.setPressed(false);
                    return true;
                default:
                    return true;
            }
        });
        return t;
    }

    private void stopRepeat() {
        if (repeat != null) handler.removeCallbacks(repeat);
        repeat = null;
        repeating = null;
    }

    // ---------------------------------------------------------------- pieces

    private TextView text(String s, float sp, int color) {
        TextView t = new TextView(getContext());
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(color);
        return t;
    }

    private TextView button(String s, Runnable action) {
        TextView t = text(s, 11, TEXT);
        t.setGravity(Gravity.CENTER);
        t.setPadding(dp(6), 0, dp(6), 0);
        t.setBackground(pressedStates(BUTTON));
        pressable(t, action);
        return t;
    }

    private View line() {
        View rule = new View(getContext());
        rule.setBackgroundColor(LINE);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 1);
        lp.topMargin = lp.bottomMargin = dp(4);
        rule.setLayoutParams(lp);
        return rule;
    }

    // a fill, lighter while pressed: the press shows at once under the finger
    private StateListDrawable pressedStates(int fill) {
        StateListDrawable d = new StateListDrawable();
        d.addState(new int[] {android.R.attr.state_pressed}, box(PRESSED, 0, 0));
        d.addState(new int[0], box(fill, 0, 0));
        return d;
    }

    private GradientDrawable box(int fill, int border, int borderDp) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(fill);
        if (border != 0 && borderDp > 0) d.setStroke(borderDp, border);
        return d;
    }

    private int dp(float v) {
        return (int) (v * getResources().getDisplayMetrics().density + 0.5f);
    }
}

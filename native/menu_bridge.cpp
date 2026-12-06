// The mod menu's contents, src/common/menu.cpp's rows read as text and stepped one at a time. The menu is the phone's
// own views, not ImGui's: ModMenu.java draws it over the game in the activity's layout, so the game's window keeps the
// focus and SDL never pauses behind it; a JNI call per tap, not per frame. Everything runs under app::UiLock, as the
// ImGui panel did on the render thread.
#include <jni.h>

#include <iterator>
#include <mutex>
#include <string>
#include <vector>

#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>

#include "app/app.h"
#include "common/menu.h"
#include "common/translations.h"
#include "game/weapons.h"
#include "host.h"

namespace app {
std::recursive_mutex& UiLock();  // native/main.cpp
}  // namespace app

namespace {

using app::Ui;
using app::rows::Kind;
using app::rows::Row;

// the menu's tabs, the cheats first: the touch button's way to them in play. WEAPONS: no rows, the weapon panel
// alone (menu.cpp kWeaponsPage). EFFECTS: the visual effects shown or left out, a page the game's own menu has not
struct Tab {
    int page;  // as rows::Page has them
    const char* caption;
};
constexpr Tab kTabs[] = {{4, "CHEATS"}, {7, "WEAPONS"}, {1, "TOUCH"}, {0, "GRAPHICS"}, {2, "GENERAL"}, {6, "EFFECTS"}};
constexpr int kTouchPage = 1;
constexpr int kGeneralPage = 2;
constexpr int kCreditsPage = 5;  // the title menu's CREDITS

// a tab's rows; the touch controls' page ends with the controller's sticks, as the panel had them, and the general
// tab with the credits, their links opening as on the title menu's page
std::vector<Row> TabRows(int tab) {
    std::vector<Row> out;
    if (tab < 0 || tab >= int(std::size(kTabs))) return out;
    size_t n = 0;
    const Row* list = app::rows::Page(kTabs[tab].page, &n);
    if (list) out.assign(list, list + n);
    if (kTabs[tab].page == kTouchPage) {
        out.push_back({Kind::Heading, -1, "CONTROLLER"});
        list = app::rows::Controller(&n);
        out.insert(out.end(), list, list + n);
    }
    if (kTabs[tab].page == kGeneralPage && (list = app::rows::Page(kCreditsPage, &n)))
        out.insert(out.end(), list, list + n);
    return out;
}

// what a tab shows, three strings a row: its kind and flags ("H" a heading; "V" a value, then 'd' greyed and 'o' one
// that opens something), its label and its value, both translated. Key binds stay in the game's own options
std::vector<std::string> TabText(int tab) {
    std::vector<std::string> out;
    for (const Row& r : TabRows(tab)) {
        if (r.kind == Kind::Heading) {
            out.insert(out.end(), {"H", Ui(r.label), ""});
            continue;
        }
        if (r.kind != Kind::Value) continue;
        std::string kind = "V";
        if (!app::rows::Enabled(r)) kind += 'd';
        if (app::rows::Plain(r)) kind += 't';
        else if (app::rows::Opens(r)) kind += 'o';
        out.insert(out.end(), {kind, Ui(r.label), Ui(app::rows::Value(r))});
    }
    return out;
}

// one row stepped (an arrow, a tap on an ON / OFF, an OPEN); the tab's rows back, since one may grey or change others.
// index counts the rows TabText sent
std::vector<std::string> Step(int tab, int index, int step) {
    int at = 0;
    for (const Row& r : TabRows(tab)) {
        if (r.kind != Kind::Heading && r.kind != Kind::Value) continue;
        if (at++ != index) continue;
        if (r.kind == Kind::Value && step && app::rows::Enabled(r)) app::rows::Value(r, step > 0 ? 1 : -1);
        break;
    }
    return TabText(tab);
}

// The weapons tab's panel, as one array: [0] in a level 0 / 1, [1] the last give's status, then three strings per
// weapon of the level's table: label, type, held 0 / 1
std::vector<std::string> Weapons() {
    weapons::View w = weapons::Current();
    std::vector<std::string> v = {w.in_level ? "1" : "0", w.status};
    for (const weapons::Choice& c : w.choices)
        v.insert(v.end(), {c.label, std::to_string(c.type), c.held ? "1" : "0"});
    return v;
}

jobjectArray Strings(JNIEnv* env, const std::vector<std::string>& v) {
    jclass cls = env->FindClass("java/lang/String");
    jobjectArray arr = env->NewObjectArray(jsize(v.size()), cls, nullptr);
    env->DeleteLocalRef(cls);
    if (!arr) return nullptr;
    for (size_t i = 0; i < v.size(); i++) {
        jstring s = env->NewStringUTF(v[i].c_str());
        env->SetObjectArrayElement(arr, jsize(i), s);
        env->DeleteLocalRef(s);
    }
    return arr;
}

std::string Utf(JNIEnv* env, jstring s) {
    if (!s) return {};
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string out = c ? c : "";
    if (c) env->ReleaseStringUTFChars(s, c);
    return out;
}

// one of the activity's show methods, from any thread: it shows or hides the view on its UI thread. A missing
// method leaves an exception pending, which aborts the app at the next JNI call unless cleared
void CallActivity(const char* method, bool show) {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) return;
    jclass cls = env->GetObjectClass(activity);
    jmethodID m = env->GetMethodID(cls, method, "(Z)V");
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (m) env->CallVoidMethod(activity, m, jboolean(show));
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
}

}  // namespace

namespace host {

// app::SetMenu's, from any thread: the activity shows or hides the menu on its UI thread
void ShowMenu(bool show) { CallActivity("showMenu", show); }

// touch.cpp's editor opened or closed: its bar, LayoutBar.java
void ShowLayoutBar(bool show) { CallActivity("showLayoutBar", show); }

}  // namespace host

// the layout editor's bar: a button, and what it shows (the control picked, translated, whether it can hide and is
// hidden), null once the editor closed
extern "C" JNIEXPORT void JNICALL Java_com_racas_black_LayoutBar_nativeAction(JNIEnv*, jclass, jint action) {
    touch::EditorAction(action);
}

extern "C" JNIEXPORT jobjectArray JNICALL Java_com_racas_black_LayoutBar_nativeState(JNIEnv* env, jclass) {
    std::string picked;
    bool hideable = false, hidden = false;
    if (!touch::EditorState(picked, hideable, hidden)) return nullptr;
    std::vector<std::string> v;
    {
        std::lock_guard lock(app::UiLock());
        v = {picked.empty() ? "" : Ui(picked), hideable ? "1" : "0", hidden ? "1" : "0"};
    }
    return Strings(env, v);
}

#define MENU_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_com_racas_black_ModMenu_##name

MENU_JNI(jobjectArray, nativeTabs)(JNIEnv* env, jclass) {
    std::vector<std::string> v;
    {
        std::lock_guard lock(app::UiLock());
        for (const Tab& t : kTabs) v.push_back(Ui(t.caption));
    }
    return Strings(env, v);
}

MENU_JNI(jobjectArray, nativeRows)(JNIEnv* env, jclass, jint tab) {
    std::vector<std::string> v;
    {
        std::lock_guard lock(app::UiLock());
        v = TabText(tab);
    }
    return Strings(env, v);
}

MENU_JNI(jobjectArray, nativeStep)(JNIEnv* env, jclass, jint tab, jint index, jint step) {
    std::vector<std::string> v;
    {
        std::lock_guard lock(app::UiLock());
        v = Step(tab, index, step);
    }
    return Strings(env, v);
}

MENU_JNI(jboolean, nativeRestorable)(JNIEnv*, jclass, jint tab) {
    if (tab < 0 || tab >= jint(std::size(kTabs))) return JNI_FALSE;
    return app::rows::Restorable(kTabs[tab].page) ? JNI_TRUE : JNI_FALSE;
}

MENU_JNI(void, nativeDefaults)(JNIEnv*, jclass, jint tab) {
    if (tab < 0 || tab >= jint(std::size(kTabs))) return;
    std::lock_guard lock(app::UiLock());
    if (app::rows::Restorable(kTabs[tab].page)) app::rows::Defaults(kTabs[tab].page);
}

// the recomp's own text for the menu's parts, in the language the game booted in
MENU_JNI(jstring, nativeUi)(JNIEnv* env, jclass, jstring text, jboolean caps) {
    std::string out;
    {
        std::lock_guard lock(app::UiLock());
        out = Ui(Utf(env, text), caps != JNI_FALSE);
    }
    return env->NewStringUTF(out.c_str());
}

// Close, Back, a tap beside the panel
MENU_JNI(void, nativeClose)(JNIEnv*, jclass) { app::SetMenu(false); }

MENU_JNI(jobjectArray, nativeWeapons)(JNIEnv* env, jclass) {
    std::vector<std::string> v;
    {
        std::lock_guard lock(app::UiLock());
        v = Weapons();
    }
    return Strings(env, v);
}

// 0 give the weapon of type arg, 1 fill ammo, 2 fill medkits, 3 the suppressor on the gun in hand: done on the game thread's next tick
MENU_JNI(void, nativeWeaponAction)(JNIEnv*, jclass, jint what, jint arg) {
    switch (what) {
        case 0: weapons::Give(arg); break;
        case 1: weapons::FillAmmo(); break;
        case 2: weapons::FillMedkits(); break;
        case 3: weapons::AddSuppressor(); break;
        default: break;
    }
}

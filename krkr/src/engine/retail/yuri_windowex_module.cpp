#include "ncbind/ncbind.hpp"

#include "krkrvita/retail_bootstrap.hpp"

#define NCB_MODULE_NAME TJS_W("windowEx.dll")

namespace {

void register_windowex() {
    // API inventory: wamsoft/windowEx manual.tjs and KrKr2-Next windowEx.cpp.
    // There is no desktop window manager or native message loop on Vita.
    TVPExecuteScript(TJS_W(R"TJS(
class KrkrVitaWindowExState {
    property yes { getter { return true; } setter(v) {} }
    property no { getter { return false; } setter(v) {} }
    property zero { getter { return 0; } setter(v) {} }
    property empty { getter { return void; } setter(v) {} }
}
(function() {
    var noop = function() { return void; };
    var names = ["maximize", "minimize", "showRestore", "resetWindowIcon",
        "setWindowIcon", "bringTo", "sendToBack", "registerExEvent",
        "setOverlayBitmap", "focusMenuByKey", "setMessageHook"];
    for (var i = 0; i < names.count; ++i) Window[names[i]] = noop;
    &Window.maximized = &KrkrVitaWindowExState.yes;
    &Window.minimized = &KrkrVitaWindowExState.no;
    &Window.maximizeBox = &KrkrVitaWindowExState.no;
    &Window.minimizeBox = &KrkrVitaWindowExState.no;
    &Window.disableResize = &KrkrVitaWindowExState.yes;
    &Window.enableNCMouseEvent = &KrkrVitaWindowExState.no;
    &Window.exSystemMenu = &KrkrVitaWindowExState.empty;
    Window.getClientRect = function() {
        return %[x:0, y:0, w:innerWidth, h:innerHeight];
    } incontextof null;
    Window.getWindowRect = Window.getClientRect;
    Window.getNormalRect = Window.getClientRect;
    Window.ncHitTest = function(x, y) { return 1; };
    Window.getNotificationNum = function(name) { return 0; };
    Window.getNotificationName = function(num) { return ""; };
    var hits = [["Error",65534], ["Transparent",65535], ["NoWhere",0], ["Client",1],
        ["Caption",2], ["SysMenu",3], ["Size",4], ["GrowBox",4], ["Menu",5],
        ["HScroll",6], ["VScroll",7], ["MinButton",8], ["Reduce",8], ["MaxButton",9],
        ["Zoom",9], ["Left",10], ["Right",11], ["Top",12], ["TopLeft",13],
        ["TopRight",14], ["Bottom",15], ["BottomLeft",16], ["BottomRight",17], ["Border",18]];
    for (var i = 0; i < hits.count; ++i) Window["ncht" + hits[i][0]] = hits[i][1];
    &MenuItem.rightJustify = &KrkrVitaWindowExState.no;
    &MenuItem.bmpItem = &KrkrVitaWindowExState.zero;
    &MenuItem.bmpChecked = &KrkrVitaWindowExState.zero;
    &MenuItem.bmpUnchecked = &KrkrVitaWindowExState.zero;
    MenuItem.popupEx = function() { return 0; };
    var bitmaps = [["System",1], ["Restore",2], ["Minimize",3], ["Close",5],
        ["CloseDisabled",6], ["MinimizeDisabled",7], ["PopupClose",8],
        ["PopupRestore",9], ["PopupMaximize",10], ["PopupMinimize",11]];
    for (var i = 0; i < bitmaps.count; ++i) MenuItem["bi" + bitmaps[i][0]] = bitmaps[i][1];
    if (typeof global.Pad != "undefined") Pad.registerExEvent = noop;
    if (typeof global.Debug != "undefined" && typeof Debug.console != "undefined") {
        names = ["restoreMaximize", "maximize", "restoreMaxmimize", "maxmimize",
            "setPos", "setPlacement", "bringAfter"];
        for (var i = 0; i < names.count; ++i) Debug.console[names[i]] = noop;
        Debug.console.getRect = function() { return %[x:0,y:0,w:960,h:544]; };
        Debug.console.getPlacement = function() {
            return %[x:0,y:0,w:960,h:544,minimized:false,maximized:true];
        };
    }
    System.getDisplayMonitors = function() {
        return [%[x:0,y:0,w:960,h:544,primary:true]];
    };
    System.getMonitorInfo = function() {
        return %[monitor:%[x:0,y:0,w:960,h:544],work:%[x:0,y:0,w:960,h:544]];
    };
    System.getCursorPos = function() { return %[x:0,y:0]; };
    System.setCursorPos = noop;
    System.getSystemMetrics = function(index) {
        if (index === void) throw "getSystemMetrics requires an index";
        if (index === 0 || index == "CXSCREEN" || index == "SM_CXSCREEN" ||
            index == "CXFULLSCREEN" || index == "CXVIRTUALSCREEN") return 960;
        if (index === 1 || index == "CYSCREEN" || index == "SM_CYSCREEN" ||
            index == "CYFULLSCREEN" || index == "CYVIRTUALSCREEN") return 544;
        if (index == "CMONITORS" || index == "SAMEDISPLAYFORMAT") return 1;
        return 0;
    };
    System.getDoubleClickTime = function() { return 500; };
    System.readEnvValue = function(name) { return void; };
    System.expandEnvString = function(text) { return text === void ? "" : string text; };
    System.setApplicationIcon = noop;
    System.setIconicPreview = function(iconic) { return false; };
    if (typeof System.breathe == "undefined") System.breathe = noop;
    if (typeof System.isBreathing == "undefined")
        System.isBreathing = function() { return false; };
    if (typeof System.getCPUType == "undefined") System.getCPUType = function() { return 0; };
    if (typeof System.getAboutString == "undefined")
        System.getAboutString = function() { return "Kirikiri Vita"; };
    Scripts.setEvalErrorLog = function(enabled) { return true; };
})();
delete global.KrkrVitaWindowExState;
)TJS"), TJS_W("krkrvita-windowex.tjs"), 0);
    krkrvita_boot_trace("retail-windowex-fixed-screen-ready");
}

} // namespace

NCB_PRE_REGIST_CALLBACK(register_windowex);

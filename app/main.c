// SPDX-License-Identifier: GPL-3.0-or-later
// Native macOS interface. Only controller.c can send commands to a device.
#include "controller.h"
#include "cocoa.h"
#include <glob.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH=684, HEIGHT=574, BG=0x191B20, SURFACE=0x25282F, INK=0xF4F5F7,
       MUTED=0xB1B7C2, AMBER=0xFFAA62, RED=0xC62C37, GREEN=0x6ED2AB };
enum { CONNECT=1, RESCAN, STEP, HOME_XY, ZERO, READ, FREE, STOP, MOVE=20 };
static const double steps[] = {0.1, 0.5, 1, 5, 10};
static Controller machine;
static id application, window, root, delegate;
static id ports, connect_button, scan_button, step_control, coords[3], jog[6];
static id home_button, height_field, set_button, release_button, read_button;
static id stop_button, status_dot, state_label, message, height_hint;
static unsigned displayed;

static id add(id view) {
    set(root,"addSubview:",view);
    return view;
}

static id label(const char *s, int x, int y, int w, int h, double size, double weight, unsigned color) {
    id text = frame("NSTextField",x,y,w,h);
    flag(text,"setBezeled:",NO);
    flag(text,"setDrawsBackground:",NO);
    flag(text,"setEditable:",NO);
    flag(text,"setSelectable:",NO);
    set(text,"setStringValue:",string(s));
    set(text,"setFont:",font(size,weight,false));
    set(text,"setTextColor:",rgb(color));
    return add(text);
}

static void bind(id control, long tag) {
    number(control,"setTag:",tag);
    set(control,"setTarget:",delegate);
    call1(void,control,"setAction:",SEL,sel("action:"));
}

static id button(const char *title, int tag, int x, int y, int w, int h) {
    id button = frame("NSButton",x,y,w,h);
    number(button,"setBezelStyle:",2); // flexible-height square bezel
    set(button,"setFont:",font(tag>=MOVE ? 17 : 14, 0.23, false));
    set(button,"setTitle:",string(title));
    bind(button,tag);
    return add(button);
}

static void scan(void) {
    id old = get(ports,"titleOfSelectedItem");
    get(old,"retain");
    call0(void,ports,"removeAllItems");
    glob_t devices = {0};
    if (!glob("/dev/cu.usbmodem*",0,NULL,&devices))
        for (size_t i=0; i<devices.gl_pathc; ++i)
            set(ports,"addItemWithTitle:",string(devices.gl_pathv[i]));
    globfree(&devices);
    if (old) {
        if (call1(id,ports,"itemWithTitle:",id,old)) set(ports,"selectItemWithTitle:",old);
        call0(void,old,"release");
    }
    if (integer(ports,"numberOfItems")==0)
        set(ports,"addItemWithTitle:",string("No USB printer found"));
    ++machine.revision;
}

static const char *port_name(void) {
    const char *s = call0(const char*,get(ports,"titleOfSelectedItem"),"UTF8String");
    return s && !strncmp(s,"/dev/cu.usbmodem",16) ? s : NULL;
}

static double step_mm(void) {
    long i = integer(step_control,"selectedSegment");
    return i>=0 && i<5 ? steps[i] : 1;
}

static void refresh(void) {
    Controller *c = &machine;
    if (displayed==c->revision) return;
    displayed=c->revision;
    const bool offline = c->state==OFFLINE, ready = c->state==READY;
    const bool locked = c->state==HALTED || c->state==FAULT;
    const char *names[]={"Offline","Starting","Checking","Connected","Busy","Fault","Locked"};
    unsigned color=locked ? 0xFF7E79 : ready ? GREEN : offline ? MUTED : AMBER;
    set(state_label,"setStringValue:",string(names[c->state]));
    set(state_label,"setTextColor:",rgb(color));
    background(status_dot,color,4);
    set(message,"setStringValue:",string(c->status));
    set(connect_button,"setTitle:",string(offline ? "Connect" : "Disconnect"));
    flag(connect_button,"setEnabled:",offline ? port_name()!=NULL : c->state!=BUSY);
    background(connect_button,offline && port_name() ? 0xAA5020 : 0x42464F,7);
    flag(scan_button,"setEnabled:",offline);
    flag(ports,"setEnabled:",offline);
    flag(home_button,"setEnabled:",ready);
    flag(read_button,"setEnabled:",ready && c->homed);
    flag(release_button,"setEnabled:",ready);
    flag(height_field,"setEnabled:",ready && c->homed);
    flag(set_button,"setEnabled:",ready && c->homed);
    if (!c->homed || c->op==JOG || c->op==SET_Z) set(height_field,"setStringValue:",string(""));
    set(height_hint,"setStringValue:",string(c->referenced ? "Reference set. Both Z motors move together."
                                                          : "Enter the measured gap above the paper. This leaves Z in place."));
    bool can_stop=c->identity && !offline && c->state!=HALTED;
    flag(stop_button,"setEnabled:",can_stop);
    background(stop_button,can_stop ? RED : 0x582F35,8);
    for (int a=0; a<3; ++a) {
        char reading[32]="—";
        if (c->homed && (a!=2 || c->referenced))
            snprintf(reading,sizeof reading,"%.2f",c->xyz[a]);
        set(coords[a],"setStringValue:",string(reading));
        for (int b=0; b<2; ++b)
            flag(jog[2*a+b],"setEnabled:",controller_can_jog(c,a,(b?1:-1)*step_mm()));
    }
}

static void set_height(void) {
    const char *text = call0(const char*,get(height_field,"stringValue"),"UTF8String");
    size_t n=strlen(text);
    const char *dot=strchr(text,'.');
    if (!n || n>6 || strspn(text,"0123456789.")!=n ||
        (dot && (n==1 || strlen(dot)>4 || strchr(dot+1,'.'))) ||
        !controller_run(&machine,SET_Z,2,strtod(text,NULL))) {
        set(message,"setStringValue:",string("Enter a measured clearance from 0 to 10 mm, e.g. 2.5."));
        set(height_field,"selectText:",nil);
    }
}

static void action(id self, SEL command, id sender) {
    (void)self; (void)command;
    long tag = integer(sender,"tag");
    if (tag!=STOP) controller_poll(&machine);
    switch (tag) {
        case RESCAN: scan(); break;
        case CONNECT:
            if (machine.fd>=0) controller_disconnect(&machine);
            else controller_connect(&machine,port_name());
            break;
        case STEP: ++machine.revision; break;
        case HOME_XY: controller_run(&machine,HOME,0,0); break;
        case READ: controller_run(&machine,POSITION,0,0); break;
        case FREE: controller_run(&machine,RELEASE,0,0); break;
        case ZERO: set_height(); break;
        case STOP: controller_stop(&machine); break;
        default:
            if (tag>=MOVE && tag<MOVE+6)
                controller_run(&machine,JOG,(int)(tag-MOVE)/2,((tag-MOVE)%2?1:-1)*step_mm());
    }
    refresh();
}

static void tick(id self, SEL cmd, id timer) {
    (void)self; (void)cmd; (void)timer;
    controller_poll(&machine);
    refresh();
}

// Catch Esc before a focused text field or another control consumes it.
static void event(id self, SEL cmd, id e) {
    if (integer(e,"type")==10 && call0(unsigned short,e,"keyCode")==53 && machine.identity) {
        if (!call0(BOOL,e,"isARepeat")) controller_stop(&machine);
        refresh();
        return;
    }
    struct objc_super base={self,objc_getClass("NSWindow")};
    ((void(*)(struct objc_super*,SEL,id))objc_msgSendSuper)(&base,cmd,e);
}

static BOOL flipped(id self, SEL cmd) { (void)self; (void)cmd; return YES; }
static BOOL can_close(id self, SEL cmd, id w) {
    (void)self; (void)cmd; (void)w;
    if (machine.state!=BUSY) return YES;
    set(message,"setStringValue:",string("Wait for the operation to finish or press Esc to stop."));
    return NO;
}
static unsigned long terminate(id self, SEL cmd, id app) { return can_close(self,cmd,app)?1:0; }
static BOOL last_window(id self, SEL cmd, id app) {
    (void)self; (void)cmd; (void)app; return YES;
}

static void menu_item(id menu,const char *title,const char *selector,const char *key) {
    ((id(*)(id,SEL,id,SEL,id))objc_msgSend)(menu,sel("addItemWithTitle:action:keyEquivalent:"),
                                          string(title),sel(selector),string(key));
}

static id submenu(id bar, const char *name) {
    id item=get(cls("NSMenuItem"),"new");
    id m=call1(id,alloc("NSMenu"),"initWithTitle:",id,string(name));
    set(bar,"addItem:",item);
    set(item,"setSubmenu:",m);
    return m;
}

static void build_window(void) {
    id menu=get(cls("NSMenu"),"new");
    id appmenu=submenu(menu,"Prusa Pen");
    menu_item(appmenu,"About Prusa Pen","orderFrontStandardAboutPanel:","");
    menu_item(appmenu,"Quit Prusa Pen","terminate:","q");
    id edit=submenu(menu,"Edit");
    menu_item(edit,"Cut","cut:","x");
    menu_item(edit,"Copy","copy:","c");
    menu_item(edit,"Paste","paste:","v");
    menu_item(edit,"Select All","selectAll:","a");
    set(application,"setMainMenu:",menu);
    window=((id(*)(id,SEL,CGRect,unsigned long,unsigned long,BOOL))objc_msgSend)(
        alloc("PenWindow"),sel("initWithContentRect:styleMask:backing:defer:"),
        CGRectMake(0,0,WIDTH,HEIGHT),7,2,NO);
    set(window,"setTitle:",string("Prusa Pen"));
    set(window,"setDelegate:",delegate);
    set(window,"setAppearance:",call1(id,cls("NSAppearance"),"appearanceNamed:",id,string("NSAppearanceNameDarkAqua")));
    set(window,"setBackgroundColor:",rgb(BG));
    root=frame("PenPanel",0,0,WIDTH,HEIGHT);
    set(window,"setContentView:",root);

    label("Prusa Pen",24,20,168,36,25,0.38,INK);
    ports=add(frame("NSPopUpButton",239,21,231,31));
    scan_button=button("↻",RESCAN,476,20,40,32);
    set(scan_button,"setToolTip:",string("Refresh USB ports"));
    connect_button=button("Connect",CONNECT,524,20,136,32);
    flag(connect_button,"setBordered:",NO);
    set(connect_button,"setContentTintColor:",rgb(0xFFFFFF));
    status_dot=add(frame("NSView",27,71,8,8));
    state_label=label("Offline",43,65,89,22,13,0.3,MUTED);
    message=label("",138,65,522,35,13,0,MUTED);
    background(add(frame("NSView",24,100,636,1)),0x363941,0);

    label("Jog distance",24,123,150,26,16,0.28,INK);
    step_control=add(frame("NSSegmentedControl",205,117,455,36));
    number(step_control,"setSegmentCount:",5);
    const char *titles[]={"0.1 mm","0.5 mm","1 mm","5 mm","10 mm"};
    for (long i=0;i<5;++i) {
        call2(void,step_control,"setLabel:forSegment:",id,string(titles[i]),long,i);
        call2(void,step_control,"setWidth:forSegment:",double,87.,long,i);
    }
    number(step_control,"setSelectedSegment:",2);
    bind(step_control,STEP);

    const char *axes[]={"X","Y","Z"};
    const char *minus[]={"X −","Y −","Z −"};
    const char *plus[]={"X +","Y +","Z +"};
    for (int i=0; i<3; ++i) {
        int x=24+216*i;
        background(add(frame("NSView",x,168,204,154)),SURFACE,12);
        label(axes[i],x+14,181,20,23,16,0.4,AMBER);
        label(i==2?"Paired motors":i==0?"Carriage":"Bed",x+38,183,145,20,13,0.1,MUTED);
        coords[i]=label("—",x+12,205,141,52,35,0.18,INK);
        set(coords[i],"setFont:",font(35,0.18,true));
        label("mm",x+155,225,39,22,14,0,MUTED);
        jog[2*i]=button(minus[i],MOVE+2*i,x+12,263,86,45);
        jog[2*i+1]=button(plus[i],MOVE+2*i+1,x+106,263,86,45);
    }

    home_button=button("Home X + Y",HOME_XY,21,338,210,44);
    set(home_button,"setToolTip:",string("Clear the carriage and pen first. Homing does not raise Z."));
    read_button=button("Read position",READ,237,338,210,44);
    release_button=button("Release motors",FREE,453,338,210,44);
    label("Current pen height",24,398,270,23,16,0.28,INK);
    height_field=add(frame("NSTextField",312,413,96,32));
    set(height_field,"setFont:",font(18,0,true));
    set(height_field,"setPlaceholderString:",string("0 – 10"));
    number(height_field,"setAlignment:",2);
    label("mm",415,419,38,22,14,0,MUTED);
    set_button=button("Set Z height",ZERO,453,407,210,44);
    height_hint=label("",24,425,270,46,13,0,MUTED);
    call1(void,window,"setInitialFirstResponder:",id,connect_button);

    background(add(frame("NSView",24,483,636,1)),0x363941,0);
    stop_button=button("Emergency stop    ⎋",STOP,24,501,260,52);
    set(stop_button,"setFont:",font(17,0.32,false));
    flag(stop_button,"setBordered:",NO);
    set(stop_button,"setContentTintColor:",rgb(0xFFFFFF));
    call1(long,stop_button,"sendActionOn:",unsigned long,1UL<<1);
    label("Esc sends M112 over USB.",305,506,353,23,14,0.24,INK);
    label("Keep the printer’s power switch within reach.",305,529,356,22,13,0,MUTED);
    scan();
    refresh();
}

int main(void) {
    id pool=get(cls("NSAutoreleasePool"),"new");
    application=get(cls("NSApplication"),"sharedApplication");
    call1(BOOL,application,"setActivationPolicy:",long,0);
    Class handler=objc_allocateClassPair(objc_getClass("NSObject"),"PenDelegate",0);
    class_addMethod(handler,sel("action:"),(IMP)action,"v@:@");
    class_addMethod(handler,sel("tick:"),(IMP)tick,"v@:@");
    class_addMethod(handler,sel("windowShouldClose:"),(IMP)can_close,"B@:@");
    class_addMethod(handler,sel("applicationShouldTerminate:"),(IMP)terminate,"Q@:@");
    class_addMethod(handler,sel("applicationShouldTerminateAfterLastWindowClosed:"),(IMP)last_window,"B@:@");
    objc_registerClassPair(handler);
    Class panel=objc_allocateClassPair(objc_getClass("NSView"),"PenPanel",0);
    class_addMethod(panel,sel("isFlipped"),(IMP)flipped,"B@:");
    objc_registerClassPair(panel);
    Class custom=objc_allocateClassPair(objc_getClass("NSWindow"),"PenWindow",0);
    class_addMethod(custom,sel("sendEvent:"),(IMP)event,"v@:@");
    objc_registerClassPair(custom);
    delegate=get((id)handler,"new");
    set(application,"setDelegate:",delegate);
    controller_init(&machine);
    build_window();
    call0(void,window,"center");
    set(window,"makeKeyAndOrderFront:",nil);
    flag(application,"activateIgnoringOtherApps:",YES);
    id timer=((id(*)(id,SEL,double,id,SEL,id,BOOL))objc_msgSend)(
        cls("NSTimer"),sel("timerWithTimeInterval:target:selector:userInfo:repeats:"),
        0.025,delegate,sel("tick:"),nil,YES);
    CFRunLoopAddTimer(CFRunLoopGetMain(),(CFRunLoopTimerRef)timer,kCFRunLoopCommonModes);
    call0(void,application,"run");
    controller_disconnect(&machine);
    call0(void,pool,"drain");
    return 0;
}

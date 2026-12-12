// SPDX-License-Identifier: GPL-3.0-or-later
// Small C bindings for the AppKit methods used by this window. objc_msgSend
// needs the exact argument and return types, especially on Apple silicon.
#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>

#define cls(name) ((id)objc_getClass(name))
#define sel(name) sel_registerName(name)
#define call0(r, o, m) ((r(*)(id,SEL))objc_msgSend)((o),sel(m))
#define call1(r, o, m, t, a) ((r(*)(id,SEL,t))objc_msgSend)((o),sel(m),(a))
#define call2(r, o, m, t, a, u, b) ((r(*)(id,SEL,t,u))objc_msgSend)((o),sel(m),(a),(b))
#define get(o,m) call0(id,o,m)
#define set(o,m,v) call1(void,o,m,id,v)
#define flag(o,m,v) call1(void,o,m,BOOL,v)
#define number(o,m,v) call1(void,o,m,long,v)
#define integer(o,m) call0(long,o,m)
#define string(s) call1(id,cls("NSString"),"stringWithUTF8String:",const char*,s)
#define alloc(name) get(cls(name),"alloc")

static inline id rgb(unsigned color) {
    return ((id(*)(id,SEL,double,double,double,double))objc_msgSend)(
        cls("NSColor"),sel("colorWithSRGBRed:green:blue:alpha:"),
        ((color >> 16) & 255)/255., ((color >> 8) & 255)/255., (color & 255)/255., 1.);
}

static inline id font(double size, double weight, bool mono) {
    return call2(id,cls("NSFont"), mono ? "monospacedDigitSystemFontOfSize:weight:"
                                        : "systemFontOfSize:weight:", double,size,double,weight);
}

static inline id frame(const char *name, double x, double y, double w, double h) {
    return call1(id,alloc(name),"initWithFrame:",CGRect,CGRectMake(x,y,w,h));
}

static inline void background(id view, unsigned color, double radius) {
    flag(view,"setWantsLayer:",YES);
    id layer = get(view,"layer");
    call1(void,layer,"setBackgroundColor:",CGColorRef,call0(CGColorRef,rgb(color),"CGColor"));
    call1(void,layer,"setCornerRadius:",double,radius);
}

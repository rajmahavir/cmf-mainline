#!/usr/bin/env python3
"""CMF fingerprint illumination disc (Stage 105 FP M4.3). Runs in the Phosh session as the user.
A gtk-layer-shell OVERLAY surface with an empty input region (touches pass through) that draws a
white disc over the under-display fingerprint sensor. Commands, one per line, on a FIFO:
show | hide | quit.  Usage: fp-disc.py FIFO [CX CY R]   (physical pixels; default 500 2105 100)"""
import os, sys
import gi
gi.require_version("Gtk", "3.0"); gi.require_version("GtkLayerShell", "0.1")
from gi.repository import Gtk, Gdk, GLib, GtkLayerShell
import cairo

fifo = sys.argv[1]
cx, cy, r = (int(v) for v in (sys.argv[2:5] if len(sys.argv) >= 5 else (500, 2105, 100)))
mon = Gdk.Display.get_default().get_monitor(0)
scale = 1080 / mon.get_geometry().width          # physical / logical (handles fractional scaling)
lcx, lcy, lr = cx / scale, cy / scale, r / scale
size = int(2 * lr + 2)

win = Gtk.Window()
win.set_app_paintable(True)
vis = win.get_screen().get_rgba_visual()
if vis: win.set_visual(vis)
GtkLayerShell.init_for_window(win)
GtkLayerShell.set_layer(win, GtkLayerShell.Layer.OVERLAY)
GtkLayerShell.set_namespace(win, "cmf-fingerprint")
GtkLayerShell.set_exclusive_zone(win, -1)
GtkLayerShell.set_keyboard_mode(win, GtkLayerShell.KeyboardMode.NONE)
for edge in (GtkLayerShell.Edge.TOP, GtkLayerShell.Edge.LEFT):
    GtkLayerShell.set_anchor(win, edge, True)
GtkLayerShell.set_margin(win, GtkLayerShell.Edge.LEFT, int(lcx - lr - 1))
GtkLayerShell.set_margin(win, GtkLayerShell.Edge.TOP, int(lcy - lr - 1))
win.set_size_request(size, size)

def draw(w, cr):
    cr.set_operator(cairo.OPERATOR_SOURCE); cr.set_source_rgba(0, 0, 0, 0); cr.paint()
    cr.set_operator(cairo.OPERATOR_OVER); cr.set_source_rgba(1, 1, 1, 1)
    cr.arc(size / 2, size / 2, lr, 0, 6.2832); cr.fill()
    return True
win.connect("draw", draw)
win.connect("realize", lambda w: w.input_shape_combine_region(cairo.Region()))

def on_cmd(src, cond):
    line = src.readline()
    if not line:                     # writer closed: reopen and keep listening
        return True
    c = line.strip()
    if c == "show": win.show_all()
    elif c == "hide": win.hide()
    elif c == "quit": Gtk.main_quit(); return False
    return True

if not os.path.exists(fifo): os.mkfifo(fifo, 0o620)
f = open(os.open(fifo, os.O_RDWR | os.O_NONBLOCK), "r")   # RDWR keeps it open with no writer
GLib.io_add_watch(f, GLib.IO_IN, on_cmd)
print("fp-disc: scale %.3f, logical centre (%.1f, %.1f) r %.1f" % (scale, lcx, lcy, lr), flush=True)
Gtk.main()

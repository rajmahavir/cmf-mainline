#!/usr/bin/python3
"""Request feedback on the local graphical session's locked -> unlocked edge."""
import os
from gi.repository import Gio, GLib

system = Gio.bus_get_sync(Gio.BusType.SYSTEM, None)
session = Gio.bus_get_sync(Gio.BusType.SESSION, None)
login = 'org.freedesktop.login1'
props = 'org.freedesktop.DBus.Properties'
feedback = 'org.sigxcpu.Feedback'
user_path = f'/org/freedesktop/login1/user/_{os.getuid()}'
display = None
locked = None
pending = None


def get(path, interface, name):
    return system.call_sync(login, path, props, 'Get',
                            GLib.Variant('(ss)', (login + '.' + interface, name)),
                            None, Gio.DBusCallFlags.NONE, 2000, None).unpack()[0]


def pulse():
    global pending
    pending = None
    if locked is False and get(display, 'Session', 'Active') and not get(display, 'Session', 'LockedHint'):
        try:
            reply = session.call_sync(
                feedback, '/org/sigxcpu/Feedback', feedback, 'TriggerFeedback',
                GLib.Variant('(ssa{sv}i)', ('org.cmf.Unlock', 'cmf-unlocked', {}, -1)),
                None, Gio.DBusCallFlags.NONE, 2000, None)
            print('Unlock feedback acknowledged', reply.unpack()[0], flush=True)
        except GLib.Error as exc:
            print('Unlock feedback failed:', exc.message, flush=True)
    return GLib.SOURCE_REMOVE


def refresh(*args):
    global display, locked, pending
    try:
        sid, path = get(user_path, 'User', 'Display')
        current = get(path, 'Session', 'LockedHint') if sid else None
    except GLib.Error:
        return GLib.SOURCE_CONTINUE
    if path != display or current != locked:
        unlock = path == display and locked is True and current is False
        display, locked = path, current
        print("Graphical session locked:", locked, flush=True)
        if pending:
            GLib.source_remove(pending)
            pending = None
        if unlock:
            pending = GLib.timeout_add(135, pulse)
    return GLib.SOURCE_CONTINUE


def changed(conn, sender, path, interface, member, params, *unused):
    iface, values, invalid = params.unpack()
    if path == user_path or path == display:
        if {'Display', 'LockedHint'}.intersection(set(values) | set(invalid)):
            refresh()


system.signal_subscribe(login, props, 'PropertiesChanged', None, None,
                        Gio.DBusSignalFlags.NONE, changed)
session.signal_subscribe('org.gnome.ScreenSaver','org.gnome.ScreenSaver',
                         'ActiveChanged','/org/gnome/ScreenSaver',None,
                         Gio.DBusSignalFlags.NONE,refresh)
refresh()
GLib.timeout_add(500, refresh)
GLib.MainLoop().run()


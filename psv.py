#!/usr/bin/env python3
"""Operates OnVita on a real PS Vita from a computer in the same network.

Files, starting and stopping, input and screenshots go through the Vita Companion plugin (FTP on
1337, commands on 1338); exact pictures of OnVita, memory numbers and crashing on purpose go through
OnVita's own development link (1339, src/common/devlink.c). README.md, 实机开发, has the one-time setup.
"""
import argparse
import concurrent.futures
import ftplib
import http.client
import io
import os
import socket
import struct
import sys
import time
import zlib

TITLE = "ONVT00001"
FTP_PORT, COMMAND_PORT, LINK_PORT = 1337, 1338, 1339
START_FILE = "ux0:data/OnVita/start"
BOOT_LOG = "ux0:data/krkrvita/boot-status.txt"
ENGINE_KEYS = "ux0:app/ONVT00001/krkr.ini"
SCREENSHOTS = "ux0:picture/SCREENSHOT/"
DUMPS = "ux0:data/"
# Everything else on the card, above all games and their saves, is only read.
WRITABLE = ("ux0:app/ONVT00001/", "ux0:data/OnVita/", "ux0:data/psp2core-")
LOG_TAIL = 256 * 1024


def is_open(host, port, timeout=0.5):
    try:
        socket.create_connection((host, port), timeout).close()
        return True
    except OSError:
        return False


def find_host():
    probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    probe.connect(("192.0.2.1", 9))
    prefix = probe.getsockname()[0].rsplit(".", 1)[0]
    probe.close()
    hosts = ["%s.%d" % (prefix, n) for n in range(1, 255)]
    with concurrent.futures.ThreadPoolExecutor(64) as pool:
        found = [h for h, up in zip(hosts, pool.map(lambda h: is_open(h, COMMAND_PORT), hosts)) if up]
    if len(found) != 1:
        sys.exit("found %d consoles with Vita Companion in %s.0/24; pass --host or set PSV_HOST" % (len(found), prefix))
    return found[0]


def ftp(host):
    connection = ftplib.FTP()
    connection.connect(host, FTP_PORT, timeout=30)
    connection.login()
    connection.voidcmd("TYPE I")
    return connection


def command(host, text):
    with socket.create_connection((host, COMMAND_PORT), 30) as s:
        s.sendall(text.encode() + b"\n")
        reply = b""
        while not reply.endswith(b"\n"):
            chunk = s.recv(4096)
            if not chunk:
                break
            reply += chunk
    return reply.decode(errors="replace").strip()


def link(host, method, path):
    connection = http.client.HTTPConnection(host, LINK_PORT, timeout=30)
    connection.request(method, path)
    response = connection.getresponse()
    body = response.read()
    if response.status != 200:
        sys.exit("%s %s failed: %s" % (method, path, body.decode(errors="replace").strip()))
    return body


def check_writable(path):
    ours = path.startswith(WRITABLE) or path.endswith("/krkr_args")
    if not ours or ".." in path:
        sys.exit("psv.py only reads %s; it writes %s* and <game>/krkr_args" % (path, "*, ".join(WRITABLE)))


def upload(connection, data, remote):
    # Written beside the target first, so a broken transfer never leaves a half-written binary.
    connection.storbinary("STOR " + remote + ".part", data)
    try:
        connection.delete(remote)
    except ftplib.error_perm:
        pass
    connection.rename(remote + ".part", remote)


def status(args):
    print("host       ", args.host)
    print("companion  ", command(args.host, "version"), "/", command(args.host, "nosleep status"))
    connection = ftp(args.host)
    # A running engine appends to its log every few seconds; a suspended or hung one does not.
    try:
        size = connection.size(BOOT_LOG)
        time.sleep(6)
        grown = connection.size(BOOT_LOG) - size
        stamp = connection.sendcmd("MDTM " + BOOT_LOG).split()[-1]
        print("engine log ", "+%d bytes in 6 s" % grown if grown else "unchanged for 6 s, last written %s (console clock)" % stamp)
    except ftplib.error_perm:
        print("engine log ", "none")
    # Which button sends Enter or a right click depends on the confirm-button setting.
    keys = io.BytesIO()
    try:
        connection.retrbinary("RETR " + ENGINE_KEYS, keys.write)
        print("engine keys", " ".join(l for l in keys.getvalue().decode().split() if l.startswith("bind.")) or "defaults")
    except ftplib.error_perm:
        print("engine keys", "defaults")
    if not is_open(args.host, LINK_PORT):
        print("onvita      dev link not answering: OnVita is not running or ux0:data/OnVita/devlink is missing")
        return
    for line in link(args.host, "GET", "/status").decode(errors="replace").splitlines():
        key, _, value = line.partition("=")
        if key == "uptime_us":
            key, value = "uptime", "%.1f s" % (int(value) / 1e6)
        elif key.startswith(("heap_", "free_")):
            value = "%.1f MiB" % (int(value) / 2**20)
        print("%-11s %s" % (key, value))


def ls(args):
    ftp(args.host).dir(args.path)


def push(args):
    check_writable(args.remote)
    connection = ftp(args.host)
    parts = args.remote.split("/")
    for depth in range(1, len(parts)):
        try:
            connection.mkd("/".join(parts[:depth]))
        except ftplib.error_perm:
            pass
    with open(args.local, "rb") as data:
        upload(connection, data, args.remote)
    size = connection.size(args.remote)
    if size != os.path.getsize(args.local):
        sys.exit("%s has %s bytes on the console, %d here" % (args.remote, size, os.path.getsize(args.local)))
    print("%s -> %s (%d bytes)" % (args.local, args.remote, size))


def pull(args):
    with open(args.local, "wb") as out:
        ftp(args.host).retrbinary("RETR " + args.remote, out.write)
    print("%s -> %s (%d bytes)" % (args.remote, args.local, os.path.getsize(args.local)))


def rm(args):
    check_writable(args.remote)
    connection = ftp(args.host)
    try:
        connection.delete(args.remote)
    except ftplib.error_perm:
        connection.rmd(args.remote)


def stop(args):
    print(command(args.host, "quit " + TITLE))


def front(args):
    # launch resumes a suspended OnVita without the LiveArea page.
    print(command(args.host, "screen on; launch " + TITLE))


def start(args):
    connection = ftp(args.host)
    game = args.game.rstrip("/").replace(":/", ":")
    upload(connection, io.BytesIO(game.encode() + b"\n"), START_FILE)
    command(args.host, "quit " + TITLE)
    time.sleep(1)
    print(command(args.host, "screen on; launch " + TITLE))
    # The launcher removes the file when it has read it.
    for _ in range(30):
        time.sleep(1)
        try:
            connection.size(START_FILE)
        except ftplib.error_perm:
            break
    else:
        connection.delete(START_FILE)
        sys.exit("the launcher did not read %s within 30 s: an OnVita built before the start file "
                 "only shows its game list (psv.py shot, then press or tap)" % START_FILE)
    time.sleep(3)
    status(args)
    # The engines are handed ux0:/folder for a game listed as ux0:folder.
    if is_open(args.host, LINK_PORT) and ("argv=" + game).encode() not in link(args.host, "GET", "/status").replace(b":/", b":"):
        sys.exit("OnVita is at its game list: it does not list %s" % args.game)


def log(args):
    connection = ftp(args.host)
    skip = max(0, connection.size(args.path) - LOG_TAIL) & ~1
    data = bytearray()
    connection.retrbinary("RETR " + args.path, data.extend, rest=skip or None)
    # The engine's console log is UTF-16, the rest UTF-8.
    text = data.decode("utf-16" if data[:2] in (b"\xff\xfe", b"\xfe\xff") or data[1:2] == b"\0" else "utf-8", errors="replace")
    print("\n".join(text.splitlines()[-args.lines:]))


def screenshots(connections):
    # The system files each screenshot in a short-named folder of its choosing, often an old one
    # whose listed time does not change, so every folder is listed: a few connections in parallel
    # keep that under a second (the console accepts only a handful of FTP clients).
    folders = [SCREENSHOTS + os.path.basename(f.rstrip("/")) for f in connections[0].nlst(SCREENSHOTS)]
    count = len(connections)
    with concurrent.futures.ThreadPoolExecutor(count) as pool:
        parts = pool.map(lambda i: [f + "/" + os.path.basename(n) for f in folders[i::count]
                                    for n in connections[i].nlst(f)], range(count))
    return set(folders), {name for part in parts for name in part}


def shot(args):
    if args.app:
        return app_shot(args)
    connections = [ftp(args.host) for _ in range(3)]
    folders, before = screenshots(connections)
    # The system's own PS+START screenshot sees whatever is on screen, the home screen and LiveArea
    # included. With PS held first the system keeps START from the app in front.
    command(args.host, "press ps; wait 50ms; press start; wait 200ms; release start; wait 50ms; release ps")
    connection, size = connections[0], None
    for _ in range(20):
        time.sleep(0.5)
        new = sorted(screenshots(connections)[1] - before)
        if not new:
            continue
        # Fetched once the system has finished writing it.
        current = connection.size(new[-1])
        if current and current == size:
            break
        size = current
    else:
        sys.exit("no screenshot within 10 s: the app in front may not allow them")
    with open(args.file, "wb") as out:
        connection.retrbinary("RETR " + new[-1], out.write)
    # Leave the memory card as it was.
    connection.delete(new[-1])
    folder = new[-1].rsplit("/", 1)[0]
    if folder not in folders:
        connection.rmd(folder)
    print("%s (JPEG, 960x544)" % args.file)


def app_shot(args):
    data = link(args.host, "GET", "/screen")
    width, height, pitch, pixel_format = struct.unpack_from("<4I", data)
    if pixel_format != 0:
        sys.exit("unknown framebuffer format 0x%x" % pixel_format)
    # A8B8G8R8: red comes first in memory.
    raw = bytearray()
    for y in range(height):
        row = data[16 + y * pitch * 4:16 + (y * pitch + width) * 4]
        rgb = bytearray(width * 3)
        rgb[0::3], rgb[1::3], rgb[2::3] = row[0::4], row[1::4], row[2::4]
        raw += b"\0" + rgb

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    with open(args.file, "wb") as out:
        out.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">2I5B", width, height, 8, 2, 0, 0, 0))
                  + chunk(b"IDAT", zlib.compress(bytes(raw))) + chunk(b"IEND", b""))
    print("%s (%dx%d)" % (args.file, width, height))


def dumps(connection):
    return sorted(n for n in map(os.path.basename, connection.nlst(DUMPS)) if n.startswith("psp2core-"))


def crash(args, known=()):
    connection = ftp(args.host)
    # The system writes a dump as .tmp and renames it when it is complete.
    for _ in range(120):
        names = [n for n in dumps(connection) if n not in known]
        if names and not names[-1].endswith(".tmp"):
            break
        if not names and not known:
            sys.exit("no crash dump in %s" % DUMPS)
        time.sleep(1)
    else:
        sys.exit("no finished crash dump after 120 s: %s" % (names[-1] if names else "the system has not started one"))
    local = args.file or names[-1]
    with open(local, "wb") as out:
        connection.retrbinary("RETR " + DUMPS + names[-1], out.write)
    print("%s%s -> %s (%d bytes)" % (DUMPS, names[-1], local, os.path.getsize(local)))


def abort(args):
    if not is_open(args.host, LINK_PORT):
        sys.exit("dev link not answering: OnVita is not running or ux0:data/OnVita/devlink is missing")
    known = dumps(ftp(args.host))
    try:
        link(args.host, "POST", "/crash")
    except (OSError, http.client.HTTPException):
        pass  # the process dies before it can answer
    crash(args, known)


def press(args):
    buttons = args.buttons.split("+")
    print(command(args.host, "; ".join(["press " + b for b in buttons] + ["wait %dms" % args.ms] + ["release " + b for b in buttons])))


def tap(args):
    # The touch panel has twice the screen's resolution.
    print(command(args.host, "press front-touch 0 %d %d; wait %dms; release front-touch 0" % (args.x * 2, args.y * 2, args.ms)))


def unlock(args):
    # Synthetic input does not keep the display awake, so an idle console turns its screen off
    # and shows the lock screen when woken. Peeling it from the top-right corner unlocks it; on
    # LiveArea the same gesture closes the app, so use this only when a shot shows the lock screen.
    # Vita Companion rejects long command chains, so the drag uses few points.
    points = [(950 - i * 55, 10 + i * 38) for i in range(14)]
    drag = "; ".join("press front-touch 0 %d %d; wait 40ms" % (x * 2, y * 2) for x, y in points)
    print(command(args.host, "screen on; wait 500ms; " + drag + "; release front-touch 0"))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--host", default=os.environ.get("PSV_HOST"), help="console address; default $PSV_HOST, else the local /24 is searched")
    commands = parser.add_subparsers(dest="command", required=True)

    def add(function, description, *arguments):
        sub = commands.add_parser(function.__name__, help=description)
        for name, options in arguments:
            sub.add_argument(name, **options)
        sub.set_defaults(function=function)

    add(status, "plugin version, whether the engine still writes its log, its button bindings; "
        "with the dev link also firmware, arguments and memory")
    add(ls, "list a folder", ("path", {}))
    add(push, "copy a file to the console", ("local", {}), ("remote", {}))
    add(pull, "copy a file from the console", ("remote", {}), ("local", {}))
    add(rm, "delete a file or empty folder", ("remote", {}))
    add(start, "close OnVita and start it with a game", ("game", {"help": "game folder, e.g. ux0:onsemu/name"}))
    add(stop, "close OnVita")
    add(log, "print the end of a log", ("path", {"nargs": "?", "default": BOOT_LOG}), ("-n", {"dest": "lines", "type": int, "default": 40}))
    add(shot, "save what the screen shows as a JPEG; --app saves OnVita's own picture losslessly as a PNG through the dev link",
        ("file", {}), ("--app", {"action": "store_true"}))
    add(front, "bring OnVita to the front: resume it from LiveArea, or start its game list")
    add(unlock, "turn the screen on and peel away the lock screen; only when a shot shows it, "
        "since on LiveArea the same gesture closes the app")
    add(crash, "fetch the newest crash dump", ("file", {"nargs": "?"}))
    add(abort, "kill a hung OnVita by a crash and fetch the dump of all its threads; unsaved progress is lost", ("file", {"nargs": "?"}))
    add(press, "hold buttons, e.g. cross or l+r", ("buttons", {}), ("--ms", {"type": int, "default": 100}))
    add(tap, "touch the screen at a pixel of 960x544", ("x", {"type": int}), ("y", {"type": int}), ("--ms", {"type": int, "default": 100}))

    args = parser.parse_args()
    args.host = args.host or find_host()
    try:
        args.function(args)
    except (OSError, ftplib.Error, http.client.HTTPException) as error:
        sys.exit("%s: %s" % (args.command, error))


if __name__ == "__main__":
    main()

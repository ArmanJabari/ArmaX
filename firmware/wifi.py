import time
import machine
import tui
from protocol import *

SPIN_MS = 166
CONNECT_TIMEOUT_MS = 15000


def split_args(text):
    args = []
    cur = ""
    quoted = False
    started = False
    for c in text:
        if c == '"' and (quoted or not started):
            quoted = not quoted
            started = True
        elif c == " " and not quoted:
            if started:
                args.append(cur)
                cur = ""
                started = False
        else:
            cur += c
            started = True
    if started:
        args.append(cur)
    return args


def get_wlan():
    try:
        import network
        wlan = network.WLAN(network.STA_IF)
        if not wlan.active():
            wlan.active(True)
        if wlan.active():
            return network, wlan
    except Exception:
        pass
    return None, None


def clean(raw):
    return "".join(chr(b) if 32 <= b <= 126 else "?" for b in raw)


def fit(text, width):
    if len(text) <= width:
        return text
    return text[:width - 3] + "..."


def security_name(mode):
    if mode & 4:
        return "WPA2"
    if mode & 2:
        return "WPA"
    if mode & 1:
        return "WEP"
    return "OPEN"


def show_status(term, text):
    term.status = text
    term.render(show_cursor=False)


def scan(term, wlan):
    def tick(timer):
        if term.status is not None:
            term.render(show_cursor=False)

    show_status(term, "SCANNING")
    timer = None
    try:
        timer = machine.Timer(mode=machine.Timer.PERIODIC, period=SPIN_MS, callback=tick)
        found = wlan.scan()
    except KeyboardInterrupt:
        term.push_line("SCAN_CANCELED")
        return
    except Exception:
        term.push_line("SCAN_FAILED")
        return
    finally:
        if timer is not None:
            timer.deinit()
        term.status = None

    best = {}
    for entry in found:
        name = bytes(entry[0])
        if not name.strip(b"\x00"):
            continue
        if name not in best or entry[3] > best[name][3]:
            best[name] = entry

    lines = []
    for entry in sorted(best.values(), key=lambda e: e[3], reverse=True):
        prefix = "%-6s [%d] " % ("[" + security_name(entry[4]) + "]", entry[3])
        lines.append(prefix + fit(clean(entry[0]), term.COLS - len(prefix)))

    if not lines:
        term.push_line("NO_NETWORKS")
    elif len(lines) <= 17:
        for ln in lines:
            term.push_line(ln)
    else:
        tui.paginate_lines(term, "WIFI LIST", lines)


def connect(term, network, wlan, ssid, key):
    drain_stdin()
    show_status(term, "CONNECTING")
    result = "CONNECT_TIMEOUT"
    errors = {
        network.STAT_WRONG_PASSWORD: "WRONG_PASSWORD",
        network.STAT_NO_AP_FOUND: "NETWORK_NOT_FOUND",
        network.STAT_CONNECT_FAIL: "CONNECT_FAILED",
    }
    try:
        wlan.disconnect()
        time.sleep_ms(100)
        if key:
            wlan.connect(ssid, key)
        else:
            wlan.connect(ssid)
        start = time.ticks_ms()
        drawn = start
        while time.ticks_diff(time.ticks_ms(), start) < CONNECT_TIMEOUT_MS:
            state = wlan.status()
            if state == network.STAT_GOT_IP:
                result = "CONNECTED"
                break
            if state in errors:
                result = errors[state]
                break
            ev = read_event(40)
            if ev is not None:
                if ev[0] == "KEY" and ev[1] == KEY_ESC:
                    result = "CONNECT_CANCELED"
                    break
                if ev[0] == "SYNC":
                    term.render(show_cursor=False, force=True)
            now = time.ticks_ms()
            if time.ticks_diff(now, drawn) >= SPIN_MS:
                term.render(show_cursor=False)
                drawn = now
    except KeyboardInterrupt:
        result = "CONNECT_CANCELED"
    except Exception:
        result = "CONNECT_FAILED"

    if result != "CONNECTED":
        try:
            wlan.disconnect()
        except Exception:
            pass
    term.status = None
    term.push_line(result)


def disconnect(term, wlan):
    if not wlan.isconnected():
        term.push_line("NOT_CONNECTED")
        return
    wlan.disconnect()
    term.push_line("DISCONNECTED")


def info(term, wlan):
    if not wlan.isconnected():
        term.push_line("NOT_CONNECTED")
        return
    ip, mask, gateway, dns = wlan.ifconfig()
    try:
        ssid = clean(wlan.config("ssid").encode())
    except Exception:
        ssid = "?"
    mac = ":".join("%02X" % b for b in wlan.config("mac"))
    rssi = wlan.status("rssi")
    if rssi >= -60:
        quality = "GOOD"
    elif rssi >= -75:
        quality = "FAIR"
    else:
        quality = "WEAK"
    term.push_line("SSID : " + fit(ssid, term.COLS - 7))
    term.push_line("IP   : " + ip)
    term.push_line("MASK : " + mask)
    term.push_line("GW   : " + gateway)
    term.push_line("DNS  : " + dns)
    term.push_line("MAC  : " + mac)
    term.push_line("RSSI : %d dBm (%s)" % (rssi, quality))


def handle(line, term):
    args = split_args(line)[1:]
    option = args[0].lower() if args else ""
    single = option in ("-l", "-d", "-i") and len(args) == 1
    joining = option == "-c" and len(args) in (2, 3)
    if not single and not joining:
        term.push_line("UNKNOWN_COMMAND")
        return

    network, wlan = get_wlan()
    if wlan is None:
        term.push_line("WIFI_NOT_SUPPORTED")
        return

    try:
        if option == "-l":
            scan(term, wlan)
        elif option == "-c":
            connect(term, network, wlan, args[1], args[2] if len(args) == 3 else None)
        elif option == "-d":
            disconnect(term, wlan)
        else:
            info(term, wlan)
    except Exception:
        term.status = None
        term.push_line("WIFI_FAILED")

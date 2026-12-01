import machine
import sys
import select
import gc
import os
import time

boot = time.ticks_ms()

led = machine.Pin("LED", machine.Pin.OUT)
sensor_temp = machine.ADC(4)
conversion_factor = 3.3 / 65535

poller = select.poll()
poller.register(sys.stdin, select.POLLIN)

PROTECTED = ("main.py",)
CTRL_TOKENS = (
    "__clear__",
    "__run_start__",
    "__run_end__",
    "__key_start__",
    "__key_end__",
    "__send_file__",
    "__put_ready__",
    "__ack__",
    "__put_ok__",
    "__put_err__",
)
HELP = (
    "led 0           LED Off",
    "led 1           LED On",
    "cpu -t          Temperature",
    "cpu -f          Get Frequency",
    "cpu -f <MHz>    Set Freq (48-250)",
    "ram -f          Free RAM",
    "ram -a          Used RAM",
    "ram -t          Total RAM",
    "disk -f         Free Disk",
    "disk -a         Used Disk",
    "disk -t         Total Disk",
    "uptime          Time Since Boot",
    "cd <path>       Change Dir",
    "ls              List All",
    "ls -d           List Dirs",
    "ls -f           List Files",
    "ls -f <ext>     List By Ext",
    "mk -f <n..>     Make File",
    "mk -d <n..>     Make Dir",
    "rm -f <n..>     Remove File",
    "rm -d <n..>     Remove Dir",
    "write <n> <txt> Write Text To File",
    "view <name>     View File",
    "run <name>      Run Script",
    "upload          Drop File On Window",
    "clear           Clear Screen",
    "sys -u          Update Firmware",
    "help            This List",
)

def get_short_path():
    cwd = os.getcwd()
    if cwd == "/":
        return "ROOT:/"
    parts = [p for p in cwd.split("/") if p]
    if len(parts) <= 2:
        return "ROOT:/" + "/".join(parts)
    return "ROOT:/.../" + parts[-2] + "/" + parts[-1]

def is_protected(name):
    return name.rstrip("/").split("/")[-1] in PROTECTED

def file_exists(name):
    try:
        os.stat(name)
        return True
    except OSError:
        return False

def get_next_filename(name):
    if "." in name and not name.startswith("."):
        base, ext = name.rsplit(".", 1)
        ext = "." + ext
    else:
        base = name
        ext = ""
    n = 2
    while True:
        candidate = f"{base}({n}){ext}"
        if not file_exists(candidate):
            return candidate
        n += 1

def drain_stdin():
    while poller.poll(0):
        sys.stdin.read(1)

def format_entry(entry):
    full_name = entry[0]
    if entry[1] == 0x4000:
        tag = "[DIR]"
        name = full_name
    else:
        if "." in full_name and not full_name.startswith("."):
            name, ext = full_name.rsplit(".", 1)
            tag = f"[{ext[:4].upper()}]"
        else:
            name = full_name
            tag = "[FILE]"

    if len(name) > 20:
        name = name[:17] + "..."

    tag_padded = tag + " " * (7 - len(tag))

    if entry[1] == 0x4000:
        return f"{tag_padded}{name}/\n"
    return f"{tag_padded}{name} ({entry[3]}B)\n"

def render_ls_page(entries, page, total_pages):
    sys.stdout.write("__clear__\n")
    sys.stdout.write(get_short_path() + "\n")
    start = page * 17
    chunk = entries[start:start + 17]
    for entry in chunk:
        sys.stdout.write(format_entry(entry))
    for _ in range(17 - len(chunk)):
        sys.stdout.write(" \n")
    sys.stdout.write(f"[{page + 1:02d}|{total_pages:02d}] (B)ACK (N)EXT (Q)UIT\n")

def load_view_lines(fname, width=36):
    lines = []
    with open(fname, "r") as f:
        for raw_line in f:
            if "\x00" in raw_line:
                raise UnicodeError
            text = raw_line.rstrip("\r\n").replace("\t", "  ")
            if not text:
                lines.append(" ")
            else:
                for i in range(0, len(text), width):
                    chunk = text[i:i + width]
                    if chunk in CTRL_TOKENS:
                        chunk += " "
                    lines.append(chunk)
    return lines

def render_view_page(header, lines, page, total_pages):
    sys.stdout.write("__clear__\n")
    sys.stdout.write(header + "\n")
    start = page * 17
    chunk = lines[start:start + 17]
    for ln in chunk:
        sys.stdout.write(ln + "\n")
    for _ in range(17 - len(chunk)):
        sys.stdout.write(" \n")
    sys.stdout.write(f"[{page + 1:02d}|{total_pages:02d}] (B)ACK (N)EXT (Q)UIT\n")

def paginate_lines(header, lines):
    total_pages = (len(lines) + 16) // 17
    page = 0
    drain_stdin()
    sys.stdout.write("__run_start__\n__key_start__\n")
    render_view_page(header, lines, page, total_pages)
    try:
        while True:
            ch = sys.stdin.read(1)
            if not ch or ch == "\x03":
                break
            cmd = ch.lower()
            if cmd == "q":
                sys.stdout.write("__clear__\n")
                break
            elif cmd == "n":
                if page + 1 < total_pages:
                    page += 1
                    render_view_page(header, lines, page, total_pages)
            elif cmd == "b":
                if page > 0:
                    page -= 1
                    render_view_page(header, lines, page, total_pages)
    except KeyboardInterrupt:
        pass
    sys.stdout.write("__key_end__\n__run_end__\n")

def confirm_prompt(msg):
    drain_stdin()
    sys.stdout.write(msg + "\n")
    sys.stdout.write("__key_start__\n")
    result = False
    try:
        while True:
            ch = sys.stdin.read(1)
            if not ch or ch == "\x03":
                break
            c = ch.lower()
            if c == "y":
                result = True
                break
            elif c == "n":
                break
    except KeyboardInterrupt:
        result = False
    finally:
        sys.stdout.write("__key_end__\n")
    return result

def is_unsafe_target(name):
    n = name.rstrip("/") or "/"
    if n == "/" or n.split("/")[-1] in (".", ".."):
        return True
    cwd = os.getcwd()
    target = n if n.startswith("/") else cwd.rstrip("/") + "/" + n
    return cwd == target or cwd.startswith(target + "/")

def tree_has_protected(path):
    for entry in list(os.ilistdir(path)):
        if is_protected(entry[0]):
            return True
        if entry[1] == 0x4000 and tree_has_protected(path.rstrip("/") + "/" + entry[0]):
            return True
    return False

def remove_tree(path):
    base = path.rstrip("/")
    for entry in list(os.ilistdir(path)):
        full = base + "/" + entry[0]
        if entry[1] == 0x4000:
            remove_tree(full)
        else:
            os.remove(full)
    os.rmdir(path)

def remove_dir(name):
    try:
        os.rmdir(name)
        return
    except OSError:
        pass
    try:
        if not (os.stat(name)[0] & 0x4000) or not os.listdir(name):
            sys.stdout.write(f"RM_FAILED: {name}\n")
            return
    except OSError:
        sys.stdout.write(f"RM_FAILED: {name}\n")
        return
    if is_unsafe_target(name) or tree_has_protected(name):
        sys.stdout.write(f"RM_FAILED: {name}\n")
        return
    if not confirm_prompt(f"{name} NOT EMPTY. DELETE ALL? Y/N"):
        sys.stdout.write("RM_CANCELED\n")
        return
    try:
        remove_tree(name)
    except Exception:
        sys.stdout.write(f"RM_FAILED: {name}\n")

def receive_file(fname, total):
    drain_stdin()
    sys.stdout.write("__send_file__\n")
    if not poller.poll(3000):
        sys.stdout.write("UPLOAD FAILED\n")
        return
    go = sys.stdin.readline().strip()
    if go != "PUT_GO":
        sys.stdout.write("UPLOAD FAILED\n")
        return
    f = None
    try:
        f = open(fname, "wb")
        sys.stdout.write("__put_ready__\n")
        written = 0
        ok = True
        while written < total:
            if not poller.poll(3000):
                ok = False
                break
            chunk_line = sys.stdin.readline()
            if not chunk_line:
                ok = False
                break
            hex_str = chunk_line.strip()
            if not hex_str:
                continue
            raw_bytes = bytes.fromhex(hex_str)
            f.write(raw_bytes)
            written += len(raw_bytes)
            sys.stdout.write("__ack__\n")
        f.close()
        f = None
        if ok and written == total:
            sys.stdout.write("__put_ok__\n")
            sys.stdout.write("UPLOAD WAS SUCCESSFUL\n")
        else:
            try:
                os.remove(fname)
            except Exception:
                pass
            sys.stdout.write("__put_err__\n")
            sys.stdout.write("UPLOAD FAILED\n")
    except Exception:
        if f is not None:
            try:
                f.close()
            except Exception:
                pass
        try:
            os.remove(fname)
        except Exception:
            pass
        sys.stdout.write("__put_err__\n")
        sys.stdout.write("UPLOAD FAILED\n")

while True:
    events = poller.poll(50)
    if events:
        line = sys.stdin.readline().strip()
        raw = line.lower()

        if raw == "identify":
            sys.stdout.write("PICO_W_OK\n")

        elif raw == "clear":
            sys.stdout.write("__clear__\n")

        elif raw == "help":
            if len(HELP) <= 17:
                for ln in HELP:
                    sys.stdout.write(ln + "\n")
            else:
                paginate_lines("HELP LIST", HELP)

        elif raw == "led 1":
            led.value(1)
            sys.stdout.write("LED_ON\n")
        elif raw == "led 0":
            led.value(0)
            sys.stdout.write("LED_OFF\n")

        elif raw == "cpu -t":
            reading = sensor_temp.read_u16() * conversion_factor
            temperature = 27 - (reading - 0.706) / 0.001721
            sys.stdout.write(f"{temperature:.1f} C\n")
        elif raw == "cpu -f":
            sys.stdout.write(f"{machine.freq() // 1000000} MHZ\n")
        elif raw.startswith("cpu -f "):
            try:
                target_mhz = int(raw.split()[2])
                if 48 <= target_mhz <= 250:
                    machine.freq(target_mhz * 1000000)
                    sys.stdout.write(f"FREQ_SET_{target_mhz}MHZ\n")
                else:
                    sys.stdout.write("INVALID_FREQ\n")
            except Exception:
                sys.stdout.write("INVALID_FREQ\n")

        elif raw == "ram -f":
            sys.stdout.write(f"{gc.mem_free() // 1024} KB ({(gc.mem_free() * 100) // (gc.mem_free() + gc.mem_alloc())}%)\n")
        elif raw == "ram -a":
            sys.stdout.write(f"{gc.mem_alloc() // 1024} KB ({(gc.mem_alloc() * 100) // (gc.mem_free() + gc.mem_alloc())}%)\n")
        elif raw == "ram -t":
            sys.stdout.write(f"{(gc.mem_free() + gc.mem_alloc()) // 1024} KB\n")

        elif raw == "disk -f":
            stat = os.statvfs('/')
            sys.stdout.write(f"{(stat[0] * stat[3]) // 1024} KB ({(stat[3] * 100) // stat[2]}%)\n")
        elif raw == "disk -a":
            stat = os.statvfs('/')
            sys.stdout.write(f"{(stat[0] * (stat[2] - stat[3])) // 1024} KB ({((stat[2] - stat[3]) * 100) // stat[2]}%)\n")
        elif raw == "disk -t":
            stat = os.statvfs('/')
            sys.stdout.write(f"{(stat[0] * stat[2]) // 1024} KB\n")

        elif raw == "uptime":
            total = time.ticks_diff(time.ticks_ms(), boot) // 1000
            sys.stdout.write(f"{total // 3600:02d}:{(total // 60) % 60:02d}:{total % 60:02d}\n")

        elif raw.startswith("cd "):
            parts = line.split(None, 1)
            if len(parts) < 2 or not parts[1].strip():
                sys.stdout.write("MISSING_PATH\n")
            else:
                path = parts[1].strip()
                try:
                    os.chdir(path)
                    sys.stdout.write("DIR_CHANGED\n")
                except Exception:
                    sys.stdout.write("INVALID_PATH\n")

        elif raw == "ls" or raw.startswith("ls "):
            parts = raw.split()
            if len(parts) == 1:
                entries = [e for e in os.ilistdir() if not is_protected(e[0])]
            elif len(parts) == 2 and parts[1] == "-d":
                entries = [e for e in os.ilistdir() if not is_protected(e[0]) and e[1] == 0x4000]
            elif len(parts) == 2 and parts[1] == "-f":
                entries = [e for e in os.ilistdir() if not is_protected(e[0]) and e[1] != 0x4000]
            elif len(parts) == 3 and parts[1] == "-f":
                ext = parts[2].lstrip(".")
                if not ext:
                    entries = [
                        e for e in os.ilistdir()
                        if not is_protected(e[0])
                        and e[1] != 0x4000
                        and ("." not in e[0] or e[0].startswith("."))
                    ]
                else:
                    suffix = "." + ext
                    entries = [
                        e for e in os.ilistdir()
                        if not is_protected(e[0])
                        and e[1] != 0x4000
                        and e[0].lower().endswith(suffix)
                    ]
            else:
                sys.stdout.write("UNKNOWN_COMMAND\n")
                continue

            entries.sort(key=lambda e: (0 if e[1] == 0x4000 else 1, e[0].lower()))
            if not entries:
                sys.stdout.write(get_short_path() + "\n")
                sys.stdout.write("EMPTY\n")
            elif len(entries) <= 17:
                sys.stdout.write(get_short_path() + "\n")
                for entry in entries:
                    sys.stdout.write(format_entry(entry))
            else:
                total_pages = (len(entries) + 16) // 17
                page = 0
                drain_stdin()
                sys.stdout.write("__run_start__\n__key_start__\n")
                render_ls_page(entries, page, total_pages)
                try:
                    while True:
                        ch = sys.stdin.read(1)
                        if not ch or ch == "\x03":
                            break
                        cmd = ch.lower()
                        if cmd == "q":
                            sys.stdout.write("__clear__\n")
                            break
                        elif cmd == "n":
                            if page + 1 < total_pages:
                                page += 1
                                render_ls_page(entries, page, total_pages)
                        elif cmd == "b":
                            if page > 0:
                                page -= 1
                                render_ls_page(entries, page, total_pages)
                except KeyboardInterrupt:
                    pass
                sys.stdout.write("__key_end__\n__run_end__\n")

        elif raw.startswith("mk -f ") or raw.startswith("mk -d "):
            parts = line.split()
            if len(parts) < 3:
                sys.stdout.write("MISSING_NAME\n")
            else:
                mode = parts[1].lower()
                for name in parts[2:]:
                    if len(name) > 20 or is_protected(name):
                        sys.stdout.write(f"MK_FAILED: {name}\n")
                    else:
                        try:
                            if mode == "-f":
                                target = name
                                if file_exists(name):
                                    if not confirm_prompt(f"{name} EXISTS. REPLACE? Y/N"):
                                        target = get_next_filename(name)
                                open(target, "w").close()
                            else:
                                os.mkdir(name)
                        except Exception:
                            sys.stdout.write(f"MK_FAILED: {name}\n")

        elif raw.startswith("rm -f ") or raw.startswith("rm -d "):
            parts = line.split()
            if len(parts) < 3:
                sys.stdout.write("MISSING_NAME\n")
            else:
                mode = parts[1].lower()
                for name in parts[2:]:
                    if is_protected(name):
                        sys.stdout.write(f"RM_FAILED: {name}\n")
                        continue
                    try:
                        if mode == "-f":
                            os.remove(name)
                        else:
                            remove_dir(name)
                    except Exception:
                        sys.stdout.write(f"RM_FAILED: {name}\n")

        elif raw.startswith("write "):
            parts = line.split(None, 2)
            if len(parts) < 3 or not parts[1].strip():
                sys.stdout.write("INVALID_ARGS\n")
            else:
                name = parts[1].strip()
                text = parts[2].replace("\\n", "\n").replace("\\t", "\t")
                if is_protected(name):
                    sys.stdout.write("WRITE_FAILED\n")
                else:
                    try:
                        with open(name, "w") as f:
                            f.write(text)
                        sys.stdout.write("FILE_WRITTEN\n")
                    except Exception:
                        sys.stdout.write("WRITE_FAILED\n")

        elif raw == "view" or raw.startswith("view "):
            parts = line.split(None, 1)
            if len(parts) < 2 or not parts[1].strip():
                sys.stdout.write("MISSING_NAME\n")
            else:
                req_name = parts[1].strip()
                fname = None
                for entry in os.ilistdir():
                    if not (entry[1] & 0x4000) and entry[0] == req_name:
                        fname = entry[0]
                        break
                if fname is None:
                    sys.stdout.write("FILE_NOT_FOUND\n")
                elif is_protected(fname):
                    sys.stdout.write("PROTECTED FILE\n")
                else:
                    try:
                        gc.collect()
                        lines = load_view_lines(fname, 36)

                        if not lines:
                            sys.stdout.write("EMPTY\n")
                        elif len(lines) <= 17:
                            for ln in lines:
                                sys.stdout.write(ln + "\n")
                        else:
                            header = fname
                            if len(header) > 36:
                                header = header[:33] + "..."
                            paginate_lines(header, lines)
                        lines = None
                        gc.collect()
                    except UnicodeError:
                        sys.stdout.write("BINARY_FILE\n")
                    except MemoryError:
                        gc.collect()
                        sys.stdout.write("FILE_TOO_LARGE\n")
                    except Exception:
                        sys.stdout.write("VIEW_FAILED\n")

        elif raw == "run" or raw.startswith("run "):
            parts = line.split(None, 1)
            if len(parts) < 2 or not parts[1].strip():
                sys.stdout.write("MISSING_NAME\n")
            else:
                req_name = parts[1].strip()
                fname = None
                for entry in os.ilistdir():
                    if not (entry[1] & 0x4000) and entry[0] == req_name:
                        fname = entry[0]
                        break
                if fname is None:
                    sys.stdout.write("FILE_NOT_FOUND\n")
                else:
                    try:
                        with open(fname, "r") as f:
                            code = f.read()
                        drain_stdin()
                        gc.collect()
                        sys.stdout.write("__run_start__\n")
                        def _run_input(prompt=""):
                            if prompt:
                                sys.stdout.write(str(prompt))
                            s = sys.stdin.readline()
                            if not s or "\x03" in s:
                                raise KeyboardInterrupt
                            return s.rstrip("\r\n")
                        def _run_clear():
                            sys.stdout.write("\n__clear__\n")
                        def _run_getch():
                            drain_stdin()
                            sys.stdout.write("\n__key_start__\n")
                            try:
                                ch = sys.stdin.read(1)
                                if not ch or ch == "\x03":
                                    raise KeyboardInterrupt
                                return ch
                            finally:
                                sys.stdout.write("__key_end__\n")
                        env = {
                            "__name__": "__main__",
                            "input": _run_input,
                            "clear": _run_clear,
                            "getch": _run_getch
                        }
                        try:
                            exec(code, env)
                        except KeyboardInterrupt:
                            sys.stdout.write("\nSTOPPED\n")
                        except Exception as e:
                            sys.stdout.write(f"\nERR: {e}\n")
                        sys.stdout.write("\n__run_end__\n")
                        gc.collect()
                    except Exception:
                        sys.stdout.write("RUN_FAILED\n")

        elif raw.startswith("__drop__ "):
            parts = line.split(None, 2)
            if len(parts) < 3 or not parts[2].strip():
                sys.stdout.write("UPLOAD FAILED\n")
            else:
                try:
                    total = int(parts[1])
                    fname = parts[2].strip()
                except Exception:
                    sys.stdout.write("UPLOAD FAILED\n")
                    continue
                if is_protected(fname):
                    sys.stdout.write("PROTECTED FILE\n")
                else:
                    try:
                        st = os.statvfs("/")
                        free_bytes = st[0] * st[3]
                        try:
                            existing_size = os.stat(fname)[6]
                            exists = True
                        except Exception:
                            existing_size = 0
                            exists = False
                        if total > free_bytes + existing_size:
                            sys.stdout.write("FILE IS HUGE\n")
                        elif exists:
                            if confirm_prompt("FILE EXISTS. REPLACE? Y/N"):
                                receive_file(fname, total)
                            else:
                                sys.stdout.write("UPLOAD CANCELED\n")
                        else:
                            receive_file(fname, total)
                    except Exception:
                        sys.stdout.write("UPLOAD FAILED\n")

        elif raw == "sys -u":
            try:
                os.remove("/main.py")
            except Exception:
                sys.stdout.write("UPDATE_FAILED\n")
            else:
                sys.stdout.write("UPDATING\n")
                time.sleep_ms(50)
                machine.reset()

        else:
            sys.stdout.write("UNKNOWN_COMMAND\n")

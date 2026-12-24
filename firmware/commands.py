import sys
import machine
import gc
import os
import time
import runner
from config import *
import tui
import files
import transfer

boot = time.ticks_ms()

led = machine.Pin("LED", machine.Pin.OUT)
sensor_temp = machine.ADC(4)
conversion_factor = 3.3 / 65535


def cpu_temp():
    voltage = sensor_temp.read_u16() * conversion_factor
    return 27 - (voltage - 0.706) / 0.001721


def usage(free, total):
    free_kb = free // 1024
    total_kb = total // 1024
    return free_kb, total_kb - free_kb, total_kb, (free * 100) // total


def ram_usage():
    gc.collect()
    free = gc.mem_free()
    return usage(free, free + gc.mem_alloc())


def disk_usage():
    st = os.statvfs("/")
    return usage(st[0] * st[3], st[0] * st[2])


def push_usage(term, info):
    free_kb, used_kb, total_kb, free_pct = info
    term.push_line("FREE : %d KB (%d%%)" % (free_kb, free_pct))
    term.push_line("USED : %d KB (%d%%)" % (used_kb, 100 - free_pct))
    term.push_line("TOTAL: %d KB" % total_kb)


def upload_file(term, size, name):
    if files.is_protected(name):
        term.push_line("PROTECTED FILE")
        return
    try:
        st = os.statvfs("/")
        free_bytes = st[0] * st[3]
        try:
            existing_size = os.stat(name)[6]
            exists = True
        except Exception:
            existing_size = 0
            exists = False
        if size > free_bytes + existing_size:
            term.push_line("FILE IS HUGE")
        elif exists:
            if tui.confirm_prompt(term, "FILE EXISTS. REPLACE? Y/N"):
                transfer.receive_file(term, name, size)
            else:
                term.push_line("UPLOAD CANCELED")
        else:
            transfer.receive_file(term, name, size)
    except Exception:
        term.push_line("UPLOAD FAILED")


def execute_command(line, disp, term):
    raw = line.strip().lower()
    line = line.strip()

    if not raw:
        return

    if raw == "clear":
        term.clear_history()

    elif raw == "help":
        if len(HELP) <= 17:
            for ln in HELP:
                term.push_line(ln)
        else:
            tui.paginate_lines(term, "HELP LIST", HELP)

    elif raw == "led 1":
        led.value(1)
        term.push_line("LED_ON")
    elif raw == "led 0":
        led.value(0)
        term.push_line("LED_OFF")

    elif raw == "cpu":
        term.push_line("TEMP : %.1f C" % cpu_temp())
        term.push_line("FREQ : %d MHZ" % (machine.freq() // 1000000))
    elif raw == "cpu -t":
        term.push_line("%.1f C" % cpu_temp())
    elif raw == "cpu -f":
        term.push_line(f"{machine.freq() // 1000000} MHZ")
    elif raw.startswith("cpu -f "):
        try:
            target_mhz = int(raw.split()[2])
            if 48 <= target_mhz <= 250:
                machine.freq(target_mhz * 1000000)
                term.push_line(f"FREQ_SET_{target_mhz}MHZ")
            else:
                term.push_line("INVALID_FREQ")
        except Exception:
            term.push_line("INVALID_FREQ")

    elif raw == "ram":
        push_usage(term, ram_usage())
    elif raw == "ram -f":
        free_kb, _, _, free_pct = ram_usage()
        term.push_line("%d KB (%d%%)" % (free_kb, free_pct))
    elif raw == "ram -a":
        _, used_kb, _, free_pct = ram_usage()
        term.push_line("%d KB (%d%%)" % (used_kb, 100 - free_pct))
    elif raw == "ram -t":
        term.push_line("%d KB" % ram_usage()[2])

    elif raw == "disk":
        push_usage(term, disk_usage())
    elif raw == "disk -f":
        free_kb, _, _, free_pct = disk_usage()
        term.push_line("%d KB (%d%%)" % (free_kb, free_pct))
    elif raw == "disk -a":
        _, used_kb, _, free_pct = disk_usage()
        term.push_line("%d KB (%d%%)" % (used_kb, 100 - free_pct))
    elif raw == "disk -t":
        term.push_line("%d KB" % disk_usage()[2])

    elif raw == "uptime":
        total = time.ticks_diff(time.ticks_ms(), boot) // 1000
        term.push_line(f"{total // 3600:02d}:{(total // 60) % 60:02d}:{total % 60:02d}")

    elif raw == "ver":
        board = sys.implementation._machine.split(" with ")[0].replace("Raspberry Pi ", "").replace("Pico2", "Pico 2")
        term.push_line("ARMAX : " + VERSION)
        term.push_line("MPY   : %d.%d.%d" % sys.implementation.version[:3])
        term.push_line("BOARD : " + board)

    elif raw.startswith("cd "):
        parts = line.split(None, 1)
        if len(parts) < 2 or not parts[1].strip():
            term.push_line("MISSING_PATH")
        else:
            path = parts[1].strip()
            try:
                os.chdir(path)
                term.push_line("DIR_CHANGED")
            except Exception:
                term.push_line("INVALID_PATH")

    elif raw == "ls" or raw.startswith("ls "):
        parts = raw.split()
        if len(parts) == 1:
            entries = [e for e in os.ilistdir() if not files.is_protected(e[0])]
        elif len(parts) == 2 and parts[1] == "-d":
            entries = [e for e in os.ilistdir() if not files.is_protected(e[0]) and e[1] == 0x4000]
        elif len(parts) == 2 and parts[1] == "-f":
            entries = [e for e in os.ilistdir() if not files.is_protected(e[0]) and e[1] != 0x4000]
        elif len(parts) == 3 and parts[1] == "-f":
            ext = parts[2].lstrip(".")
            if not ext:
                entries = [
                    e for e in os.ilistdir()
                    if not files.is_protected(e[0])
                    and e[1] != 0x4000
                    and ("." not in e[0] or e[0].startswith("."))
                ]
            else:
                suffix = "." + ext
                entries = [
                    e for e in os.ilistdir()
                    if not files.is_protected(e[0])
                    and e[1] != 0x4000
                    and e[0].lower().endswith(suffix)
                ]
        else:
            term.push_line("UNKNOWN_COMMAND")
            return

        entries.sort(key=lambda e: (0 if e[1] == 0x4000 else 1, e[0].lower()))
        if not entries:
            term.push_line(files.get_short_path())
            term.push_line("EMPTY")
        elif len(entries) <= 17:
            term.push_line(files.get_short_path())
            for entry in entries:
                term.push_line(files.format_entry(entry))
        else:
            formatted = [files.format_entry(e) for e in entries]
            tui.paginate_lines(term, files.get_short_path(), formatted)

    elif raw.startswith("mk -f ") or raw.startswith("mk -d "):
        parts = line.split()
        if len(parts) < 3:
            term.push_line("MISSING_NAME")
        else:
            mode = parts[1].lower()
            for name in parts[2:]:
                if len(name) > 20 or files.is_protected(name):
                    term.push_line(f"MK_FAILED: {name}")
                else:
                    try:
                        if mode == "-f":
                            target = name
                            if files.file_exists(name):
                                if not tui.confirm_prompt(term, f"{name} EXISTS. REPLACE? Y/N"):
                                    target = files.get_next_filename(name)
                            open(target, "w").close()
                        else:
                            os.mkdir(name)
                    except Exception:
                        term.push_line(f"MK_FAILED: {name}")

    elif raw.startswith("rm -f ") or raw.startswith("rm -d "):
        parts = line.split()
        if len(parts) < 3:
            term.push_line("MISSING_NAME")
        else:
            mode = parts[1].lower()
            for name in parts[2:]:
                if files.is_protected(name):
                    term.push_line(f"RM_FAILED: {name}")
                    continue
                try:
                    if mode == "-f":
                        os.remove(name)
                    else:
                        files.remove_dir(term, name)
                except Exception:
                    term.push_line(f"RM_FAILED: {name}")

    elif raw.startswith("write "):
        parts = line.split(None, 2)
        if len(parts) < 3 or not parts[1].strip():
            term.push_line("INVALID_ARGS")
        else:
            name = parts[1].strip()
            text = parts[2].replace("\\n", "\n").replace("\\t", "\t")
            if files.is_protected(name):
                term.push_line("WRITE_FAILED")
            else:
                try:
                    with open(name, "w") as f:
                        f.write(text)
                    term.push_line("FILE_WRITTEN")
                except Exception:
                    term.push_line("WRITE_FAILED")

    elif raw.startswith("mv ") or raw.startswith("cp "):
        parts = line.split()
        if len(parts) < 3:
            term.push_line("MISSING_NAME")
        else:
            is_move = parts[0].lower() == "mv"
            src_name = parts[1]
            dst_name = parts[2]
            fail_tag = "MV_FAILED" if is_move else "CP_FAILED"
            ok_tag = "FILE_MOVED" if is_move else "FILE_COPIED"
            if files.is_protected(src_name) or files.is_protected(dst_name):
                term.push_line(fail_tag)
            else:
                try:
                    st = os.stat(src_name)
                    if st[0] & 0x4000:
                        term.push_line("NOT_A_FILE")
                    elif not is_move and files.file_exists(dst_name):
                        term.push_line("FILE_EXISTS")
                    else:
                        if not is_move:
                            stat = os.statvfs("/")
                            if st[6] > stat[0] * stat[3]:
                                term.push_line("FILE IS HUGE")
                            else:
                                with open(src_name, "rb") as fsrc:
                                    with open(dst_name, "wb") as fdst:
                                        while True:
                                            chunk = fsrc.read(256)
                                            if not chunk:
                                                break
                                            fdst.write(chunk)
                                term.push_line(ok_tag)
                        else:
                            os.rename(src_name, dst_name)
                            term.push_line(ok_tag)
                except Exception:
                    term.push_line(fail_tag)

    elif raw == "view" or raw.startswith("view "):
        parts = line.split(None, 1)
        if len(parts) < 2 or not parts[1].strip():
            term.push_line("MISSING_NAME")
        else:
            req_name = parts[1].strip()
            fname = files.find_file(req_name)
            if fname is None:
                term.push_line("FILE_NOT_FOUND")
            elif files.is_protected(fname):
                term.push_line("PROTECTED FILE")
            else:
                try:
                    gc.collect()
                    lines = tui.load_view_lines(fname, 36)
                    if not lines:
                        term.push_line("EMPTY")
                    elif len(lines) <= 17:
                        for ln in lines:
                            term.push_line(ln)
                    else:
                        header = fname if len(fname) <= 36 else (fname[:33] + "...")
                        tui.paginate_lines(term, header, lines)
                    lines = None
                    gc.collect()
                except UnicodeError:
                    term.push_line("BINARY_FILE")
                except MemoryError:
                    gc.collect()
                    term.push_line("FILE_TOO_LARGE")
                except Exception:
                    term.push_line("VIEW_FAILED")

    elif raw == "upload" or raw.startswith("upload "):
        parts = line.split(None, 1)
        if len(parts) < 2 or not parts[1].strip():
            term.push_line("MISSING_PATH")
        else:
            info = transfer.query_path(term, parts[1].strip())
            if info is not None:
                upload_file(term, info[0], info[1])

    elif raw == "download" or raw.startswith("download "):
        parts = line.split(None, 1)
        if len(parts) < 2 or not parts[1].strip():
            term.push_line("MISSING_NAME")
        else:
            req_name = parts[1].strip()
            fname = files.find_file(req_name)
            if fname is None:
                term.push_line("FILE_NOT_FOUND")
            elif files.is_protected(fname):
                term.push_line("PROTECTED FILE")
            else:
                transfer.send_file(term, fname)

    elif raw == "run" or raw.startswith("run "):
        parts = line.split(None, 1)
        if len(parts) < 2 or not parts[1].strip():
            term.push_line("MISSING_NAME")
        else:
            req_name = parts[1].strip()
            fname = files.find_file(req_name)
            if fname is None:
                term.push_line("FILE_NOT_FOUND")
            else:
                runner.run_script(fname, disp, term)

    elif raw == "nuke":
        if not tui.confirm_prompt(term, "DELETE ALL FILES? Y/N"):
            term.push_line("NUKE_CANCELED")
        elif files.nuke_all():
            term.push_line("ALL_FILES_DELETED")
        else:
            term.push_line("NUKE_FAILED")

    elif raw == "update":
        try:
            os.remove("/main.py")
            for fname in PROTECTED:
                if fname != "main.py":
                    try:
                        os.remove("/" + fname)
                    except Exception:
                        pass
        except Exception:
            term.push_line("UPDATE_FAILED")
        else:
            sys.stdout.buffer.write(b"\xAA\x55\x06")
            term.push_line("UPDATING")
            term.render(show_cursor=False)
            time.sleep_ms(50)
            machine.reset()

    elif raw == "wifi" or raw.startswith("wifi "):
        import wifi
        wifi.handle(line, term)

    else:
        term.push_line("UNKNOWN_COMMAND")
import os
import tui
from config import PROTECTED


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
        return f"{tag_padded}{name}/"
    return f"{tag_padded}{name} ({entry[3]}B)"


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


def remove_dir(term, name):
    try:
        os.rmdir(name)
        return
    except OSError:
        pass
    try:
        if not (os.stat(name)[0] & 0x4000) or not os.listdir(name):
            term.push_line(f"RM_FAILED: {name}")
            return
    except OSError:
        term.push_line(f"RM_FAILED: {name}")
        return
    if is_unsafe_target(name) or tree_has_protected(name):
        term.push_line(f"RM_FAILED: {name}")
        return
    if not tui.confirm_prompt(term, f"{name} NOT EMPTY. DELETE ALL? Y/N"):
        term.push_line("RM_CANCELED")
        return
    try:
        remove_tree(name)
    except Exception:
        term.push_line(f"RM_FAILED: {name}")


def nuke_all():
    try:
        os.chdir("/")
        entries = list(os.ilistdir("/"))
    except Exception:
        return False

    ok = True
    for entry in entries:
        name = entry[0]
        if is_protected(name):
            continue
        full = "/" + name
        try:
            if entry[1] == 0x4000:
                if tree_has_protected(full):
                    ok = False
                else:
                    remove_tree(full)
            else:
                os.remove(full)
        except Exception:
            ok = False
    return ok


def find_file(name):
    for entry in os.ilistdir():
        if not (entry[1] & 0x4000) and entry[0] == name:
            return entry[0]
    return None

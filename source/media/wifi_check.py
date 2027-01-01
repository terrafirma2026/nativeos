"""Exercise Settings through QMP without installing anything in the Live image."""
from functools import lru_cache
from pathlib import Path
import re
import time


def profile(stream):
    if stream.isatty():
        raise ValueError("Supply the test profile through a private pipe")
    name, password = stream.readline(34), stream.readline(65)
    if not (name.endswith(b"\n") and password.endswith(b"\n") and
            1 <= len(name)-1 <= 32 and 8 <= len(password)-1 <= 63 and
            name[:-1].strip() == name[:-1] and
            all(32 <= c <= 126 for c in name[:-1]+password[:-1])):
        raise ValueError("Expected two newline-terminated ASCII fields")
    return name[:-1].decode(), keys(password[:-1].decode())


def keys(password):
    plain = "1234567890-=qwertyuiop[]asdfghjkl;'"+chr(96)+"zxcvbnm,./\\ "
    upper = '!@#$%^&*()_+QWERTYUIOP{}ASDFGHJKL:"~ZXCVBNM<>?| '
    codes = ("1 2 3 4 5 6 7 8 9 0 minus equal q w e r t y u i o p bracket_left bracket_right "
             "a s d f g h j k l semicolon apostrophe grave_accent z x c v b n m comma dot slash backslash spc").split()
    # QMP sees only predefined key names. Never interpolate input into commands.
    table = dict(zip(upper,("shift-"+code for code in codes)))
    table.update(zip(plain,codes))
    return [table[c] for c in password]


@lru_cache(maxsize=1)
def font():
    header = (Path(__file__).resolve().parents[1]/"display/font/glyphs.h").read_text()
    metrics = re.findall(r"\{([0-9,-]+)\}",header.split("glyphs[]={",1)[1].split("};",1)[0])
    data = header.split("hinted_ink[]={",1)[1].split("};",1)[0]
    return [tuple(map(int,row.split(","))) for row in metrics[192:287]], bytes(map(int,re.findall(r"\d+",data)))


def matches(image, text, top=195, prefix=False):
    # The 1280x800 Live theme uses the 12 px hinted Ubuntu glyphs.
    metrics, ink = font()
    pen = 0
    mask = set()
    for ch in text:
        at,left,bearing,w,h,advance = metrics[ord(ch)-32]
        for y in range(h):
            for x in range(w):
                if ink[at+y*w+x] > 32:
                    mask.add(((pen+32)//64+left+x,14+bearing+y))
        pen += advance
    width = pen//64 if prefix else 340
    if pen > 335*64 or not mask:
        return False
    for dy in range(top-1,top+2):
        for dx in (264,263,265):
            for y in range(20):
                start = ((dy+y)*1280+dx)*3
                row = image[start:start+width*3:3]
                if any(((x,y) in mask) != (v>45) for x,v in enumerate(row)):
                    break
            else:
                return True
    return False


def capture(g):
    path = g.serial.parent/"wifi.ppm"
    try:
        g.call("screendump",filename=str(path),format="ppm")
        header = b"P6\n1280 800\n255\n"
        with path.open("rb") as f:
            if f.read(len(header)) != header:
                raise RuntimeError("Unsupported Live display")
            image = f.read(1280*800*3)
            if len(image)!=1280*800*3:
                raise RuntimeError("Incomplete display capture")
            return image
    finally:
        path.unlink(missing_ok=True)


def wait(g, labels, prefix=False):
    end = time.monotonic()+35
    while time.monotonic()<end:
        time.sleep(.45)
        image = capture(g)
        if any(matches(image,label,prefix=prefix) for label in labels):
            return
    raise RuntimeError("Live did not confirm the expected Wi-Fi state")


def join(g, name, sequence):
    g.key("r")
    wait(g,("SCAN_COMPLETE","Scan complete"))
    for _ in range(32):
        g.key("ret")
        time.sleep(.3)
        image = capture(g)
        if matches(image,"WPA2 password",220,True):
            if matches(image,name):
                try:
                    g.key(*sequence)
                except Exception:
                    raise RuntimeError("Wi-Fi input failed") from None
                g.key("ret")
                wait(g,("WPA2 connected",),True)
                return
            g.key("esc")
        g.key("down")
    raise RuntimeError("No matching WPA2 prompt")


def reconnect(g, save, credentials):
    join(g,*credentials)
    save("connected")
    g.key("r")
    wait(g,("Disconnected",))
    save("disconnected")
    join(g,*credentials)
    save("reconnected")


def observe(g, save, credentials, seconds):
    """Join once. Never issue input during the observation window."""
    join(g,*credentials)
    save("connected")
    end = time.monotonic()+seconds
    first = None
    loss = longest = 0
    previous = None
    connected_samples = 0
    while time.monotonic()<end:
        time.sleep(.5)
        image = capture(g)
        now = time.monotonic()
        if now>end:
            break
        up = matches(image,"WPA2 connected",prefix=True)
        connected_samples += int(up)
        if previous is not None and now-previous>2:
            first = None
            loss = 0
        previous = now
        if loss>=45:
            if up:
                save("recovered")
                return "recovered", round(loss,1), connected_samples
            # Keep an established outage through association and DHCP. These
            # frames cannot establish an outage or confirm a new lease.
            if any(matches(image,s) for s in
                   ("WPA2 associated","Wi-Fi / DHCP discover","Wi-Fi / DHCP request")):
                first = None
                continue
        if up or not any(matches(image,s) for s in
                         ("QuZ reconnecting","QuZ waiting for network","Disconnected")):
            first = None
            loss = 0
        else:
            if first is None:
                first = now
            loss = max(loss,now-first)
            longest = max(longest,loss)
    if longest>=45:
        return "recovery-unconfirmed", round(longest,1), connected_samples
    return "no-qualifying-loss", round(longest,1), connected_samples

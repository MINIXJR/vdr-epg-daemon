#!/usr/bin/python3 -I
# usage: fetch.py <output-dir>
# Download all eplists files like epgd's updateEpisodes() ("GET all") and
# store them as <output-dir>/<name> (file content lines only, control chars except
# tab dropped like cSvdrpClient::readLine()).
import socket, sys, os, re
out = sys.argv[1]
s = socket.create_connection(("www.eplists.de", 2006), timeout=60)
f = s.makefile("rb")
def lines():
    for raw in f:
        raw = raw.rstrip(b"\n")
        yield bytes(c for c in raw if c >= 0x20 and c != 0x7f or c == 0x09).decode("utf-8", "replace")
it = lines()
def reply():
    res = []
    for l in it:
        code, sep, txt = int(l[:3]), l[3], l[4:]
        res.append(txt)
        if sep == " ":
            return code, res
    return 0, res
print("greeting", reply())
def send(cmd):
    s.sendall((cmd + "\n").encode())
send("CHARSET utf-8"); print("charset", reply())
send("HELLO epgtest"); print("hello", reply())
send("GET all")
n = 0; name = None; link = False
while True:
    code, res = reply()
    if code == 0: break
    if code == 218:
        link = res[1] != "not a link"
        name = res[1] if link else res[0]
    elif code == 216 and not link and name:
        body = [l for l in res if l != "End of data"]
        with open(os.path.join(out, name.replace("/", "_")), "w", encoding="utf-8") as fh:
            fh.write("\n".join(body) + "\n")
        n += 1
    elif code == 217:
        break
    elif code >= 451:
        print("error", code, res[:2]); break
print("files", n)

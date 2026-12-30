#!/usr/bin/env python3
"""
A small FTP server for testing, which talks like vsftpd and misbehaves on request.

  ftpd.py FOLDER [ADDRESS:PORT]        serve FOLDER read-only to easel/test, logging each command

From Python: Server(folder, fault="...").port. Faults are listed where they are used.
"""
import os
import socket
import sys
import threading
import time


class Server:
    def __init__(self, root, fault="", address="127.0.0.1", port=0, log=None):
        self.root, self.fault, self.log, self.connections = root, fault, log, 0
        self.commands = []
        self.sock = socket.create_server((address, port))
        self.port = self.sock.getsockname()[1]
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            c, _ = self.sock.accept()
            self.connections += 1
            threading.Thread(target=self.guard, args=(c, self.connections), daemon=True).start()

    def guard(self, c, n):
        try:
            self.serve(c, n)
        except OSError:
            pass
        finally:
            c.close()

    def listing(self, folder):
        out = ["total 99"] if self.fault == "total" else []
        year = time.localtime().tm_year
        for n in sorted(os.listdir(folder)):
            p = os.path.join(folder, n)
            s = os.stat(p)
            t = time.localtime(s.st_mtime)
            recent = 0 <= time.time() - s.st_mtime < 180 * 86400
            date = time.strftime("%b %d %H:%M" if recent else "%b %d  %Y", t)
            kind = "d" if os.path.isdir(p) else "-"
            out.append("%srw-r--r--    1 ftp      ftp      %8d %s %s" % (kind, s.st_size, date, n))
        if self.fault == "strange line":
            out.insert(1, "12-30-26  01:08PM       18749 Written by some other server")
        if self.fault == "links":
            out.insert(1, "lrwxrwxrwx    1 0  0   7 Dec 30 %d here -> there" % year)
        return "".join(l + "\r\n" for l in out).encode()

    def serve(self, c, n):
        f, fault = c.makefile("rb"), self.fault
        cwd, pasv, user = "/", None, None
        c.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

        def say(s):
            data = (s + "\r\n").encode()
            if fault == "slow replies":                 # one byte at a time
                for b in data:
                    c.sendall(bytes([b]))
                    time.sleep(0.0005)
            else:
                c.sendall(data)

        if fault == "refuse twice" and n <= 2:
            return
        if fault == "silent":
            time.sleep(30)
        if fault == "busy":
            return say("421 Too many users")
        say("220-Welcome\r\n331 is not the end of it\r\n 220 nor this\r\n220-nor this\r\n220 FTP Server"
            if fault == "long greeting" else "220 FTP Server")
        files = 0
        for line in f:
            verb, _, arg = line.rstrip(b"\r\n").decode("utf-8", "surrogateescape").partition(" ")
            self.commands.append(verb + " " + arg if arg else verb)
            if self.log:
                self.log(self.commands[-1])
            if verb == "USER":
                user = arg
                say("331 Please specify the password.")
            elif verb == "PASS":
                say("230 Login successful." if (user, arg) == ("easel", "test") else "530 Login incorrect.")
            elif verb == "TYPE":
                say("200 Switching to Binary mode.")
            elif verb == "CWD":
                new = os.path.normpath(os.path.join(cwd, arg))
                if os.path.isdir(self.root + new):
                    cwd = new
                    say("250 Directory successfully changed.")
                else:
                    say("550 Failed to change directory.")
            elif verb == "PASV":
                if fault == "no pasv":
                    say("502 Command not implemented.")
                    continue
                pasv = socket.create_server((self.sock.getsockname()[0], 0))
                ip = "172,17,0,2" if fault == "container address" else pasv.getsockname()[0].replace(".", ",")
                p = pasv.getsockname()[1]
                say("227 Entering Passive Mode (%s,%d,%d)." % (ip, p >> 8, p & 255))
            elif verb in ("LIST", "RETR"):
                path = self.root + os.path.join(cwd, arg)
                if verb == "LIST":
                    data = self.listing(self.root + cwd)
                    if fault == "empty":
                        data = b""
                else:
                    files += 1
                    if (fault == "one forbidden" and files == 2) or not os.path.isfile(path):
                        pasv.close()
                        say("550 Failed to open file.")
                        continue
                    data = open(path, "rb").read()
                d, _ = pasv.accept()
                pasv.close()
                whole = True
                if fault == "listing cut" and verb == "LIST":
                    data, whole = data[:len(data) * 2 // 3], False
                if fault == "listing cut quietly" and verb == "LIST":   # mid-line, then claims success
                    data = data[:data.rindex(b" ") - 8]
                if fault == "file cut" and files == 2:
                    data, whole = data[:len(data) // 2], False
                if fault == "file cut quietly" and files == 2:
                    data = data[:len(data) // 2]
                if fault == "file grew" and files == 2:
                    data += b"x" * 100
                early = fault == "early 226"
                say("150 Here it comes." + ("\r\n226 Transfer complete." if early else ""))
                if fault == "dies" and files == 2 and n == 1:
                    d.sendall(data[:3000])
                    d.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, b"\1\0\0\0\0\0\0\0")
                    d.close()
                    return
                if fault == "stalls" and files == 2 and n == 1:
                    d.sendall(data[:3000])
                    time.sleep(30)
                    return
                d.sendall(data)
                d.shutdown(socket.SHUT_WR)
                d.settimeout(0.01 if fault == "hasty" else 5)
                try:
                    if d.recv(1) != b"":
                        raise OSError
                except OSError:                                 # it must say goodbye properly
                    self.commands.append("RUDE")
                    if self.log:
                        self.log("(the client did not close its end)")
                d.close()
                if not early:
                    say("226 Transfer complete." if whole else "426 Failure writing network stream.")
            elif verb == "QUIT":
                if fault != "no goodbye":
                    say("221 Goodbye.")
                return
            else:
                say("500 Unknown command.")


if __name__ == "__main__":
    addr, _, p = (sys.argv[2] if len(sys.argv) > 2 else "0.0.0.0:2121").partition(":")
    Server(os.path.abspath(sys.argv[1]), os.environ.get("FAULT", ""), addr, int(p),
           lambda s: print(time.strftime("%H:%M:%S"), s if not s.startswith("PASS") else "PASS ...", flush=True))
    threading.Event().wait()

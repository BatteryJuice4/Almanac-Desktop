#!/usr/bin/env python3
"""A small CalDAV/CardDAV server for test_dav (no other use): one user "ray", password "secret".

    dav_server.py DATADIR     prints its port, then serves until stdin closes

/.well-known/caldav and carddav redirect to /dav/; /dav/ names the principal /dav/principals/ray/,
whose homes are /dav/cal/ray/ (calendars "personal" with VEVENT and VTODO, "tasks" with VTODO)
and /dav/card/ray/ (the address book "contacts"). Each resource is a file under DATADIR with the
same path; its ETag is a hash of its bytes, so the test changes the server's copies by writing the
files. PROPFIND (Depth 0 and 1), REPORT (calendar-multiget, addressbook-multiget), GET, PUT with
If-Match / If-None-Match, DELETE with If-Match.
"""
import base64
import hashlib
import os
import sys
import threading
import urllib.parse
import xml.etree.ElementTree as ET
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

DATA = os.path.abspath(sys.argv[1])
AUTH = "Basic " + base64.b64encode(b"ray:secret").decode()
COLLECTIONS = {
    "/dav/cal/ray/personal/": ("calendar", "Personal", ["VEVENT", "VTODO"]),
    "/dav/cal/ray/tasks/": ("calendar", "Tasks", ["VTODO"]),
    "/dav/card/ray/contacts/": ("addressbook", "Contacts", []),
}
HOMES = {"/dav/cal/ray/", "/dav/card/ray/"}
NS = {"d": "DAV:", "c": "urn:ietf:params:xml:ns:caldav", "a": "urn:ietf:params:xml:ns:carddav"}


def etag(data):
    return '"' + hashlib.sha1(data).hexdigest()[:16] + '"'


def esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def file_of(path):
    return os.path.join(DATA, urllib.parse.unquote(path).lstrip("/"))


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def reply(self, code, body=b"", headers=None):
        self.send_response(code)
        for k, v in (headers or {}).items():
            self.send_header(k, v)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def body(self):
        n = int(self.headers.get("Content-Length") or 0)
        return self.rfile.read(n) if n else b""

    def authorised(self):
        if self.headers.get("Authorization") != AUTH:
            self.body()
            self.reply(401, b"", {"WWW-Authenticate": 'Basic realm="test"'})
            return False
        return True

    def props_of(self, path, wanted):
        """(found xml, missing names) for one path."""
        found = []
        is_coll = path in COLLECTIONS
        for name in wanted:
            local = name.split("}")[1]
            if local == "resourcetype":
                inner = ""
                if is_coll or path in HOMES or path in ("/dav/", "/dav/principals/ray/"):
                    inner = "<d:collection/>"
                if is_coll:
                    inner += "<c:calendar/>" if COLLECTIONS[path][0] == "calendar" else "<a:addressbook/>"
                found.append("<d:resourcetype>%s</d:resourcetype>" % inner)
            elif local == "displayname" and is_coll:
                found.append("<d:displayname>%s</d:displayname>" % COLLECTIONS[path][1])
            elif local == "current-user-principal" and path.startswith("/dav/"):
                found.append("<d:current-user-principal><d:href>/dav/principals/ray/</d:href></d:current-user-principal>")
            elif local == "calendar-home-set" and path == "/dav/principals/ray/":
                found.append("<c:calendar-home-set><d:href>/dav/cal/ray/</d:href></c:calendar-home-set>")
            elif local == "addressbook-home-set" and path == "/dav/principals/ray/":
                found.append("<a:addressbook-home-set><d:href>/dav/card/ray/</d:href></a:addressbook-home-set>")
            elif local == "supported-calendar-component-set" and is_coll and COLLECTIONS[path][0] == "calendar":
                comps = "".join('<c:comp name="%s"/>' % c for c in COLLECTIONS[path][2])
                found.append("<c:supported-calendar-component-set>%s</c:supported-calendar-component-set>" % comps)
            elif local == "getetag" and not path.endswith("/") and os.path.isfile(file_of(path)):
                with open(file_of(path), "rb") as f:
                    found.append("<d:getetag>%s</d:getetag>" % esc(etag(f.read())))
            elif local in ("calendar-data", "address-data") and os.path.isfile(file_of(path)):
                with open(file_of(path), "rb") as f:
                    pre = "c" if local == "calendar-data" else "a"
                    found.append("<%s:%s>%s</%s:%s>" % (pre, local, esc(f.read().decode()), pre, local))
        return "".join(found)

    def response(self, path, wanted):
        return ("<d:response><d:href>%s</d:href><d:propstat><d:prop>%s</d:prop>"
                "<d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>" % (esc(path), self.props_of(path, wanted)))

    def multistatus(self, parts):
        body = ('<?xml version="1.0" encoding="utf-8"?><d:multistatus xmlns:d="DAV:" '
                'xmlns:c="urn:ietf:params:xml:ns:caldav" xmlns:a="urn:ietf:params:xml:ns:carddav">%s'
                '</d:multistatus>' % "".join(parts)).encode()
        self.reply(207, body, {"Content-Type": "application/xml; charset=utf-8"})

    def known(self, path):
        return path in COLLECTIONS or path in HOMES or path in ("/dav/", "/dav/principals/ray/")

    def do_PROPFIND(self):
        path = urllib.parse.urlparse(self.path).path
        if path.startswith("/.well-known/"):
            self.body()
            return self.reply(301, b"", {"Location": "/dav/"})
        if not self.authorised():
            return
        req = self.body()
        wanted = [p.tag for p in ET.fromstring(req).find("d:prop", NS)] if req else ["{DAV:}resourcetype"]
        isfile = not path.endswith("/") and os.path.isfile(file_of(path))
        if not self.known(path) and not isfile:
            return self.reply(404)
        parts = [self.response(path, wanted)]
        if self.headers.get("Depth") == "1":
            if path in HOMES:
                parts += [self.response(c, wanted) for c in COLLECTIONS if c.startswith(path)]
            elif path in COLLECTIONS:
                d = file_of(path)
                for name in sorted(os.listdir(d)) if os.path.isdir(d) else []:
                    parts.append(self.response(path + urllib.parse.quote(name), wanted))
        self.multistatus(parts)

    def do_REPORT(self):
        if not self.authorised():
            return
        root = ET.fromstring(self.body())
        wanted = [p.tag for p in root.find("d:prop", NS)]
        hrefs = [h.text for h in root.findall("d:href", NS)]
        self.multistatus([self.response(h, wanted) for h in hrefs if os.path.isfile(file_of(h))])

    def do_GET(self):
        if not self.authorised():
            return
        f = file_of(urllib.parse.urlparse(self.path).path)
        if not os.path.isfile(f):
            return self.reply(404)
        data = open(f, "rb").read()
        self.reply(200, data, {"ETag": etag(data), "Content-Type": "text/plain"})

    def do_PUT(self):
        if not self.authorised():
            return
        path = urllib.parse.urlparse(self.path).path
        data = self.body()
        f = file_of(path)
        there = os.path.isfile(f)
        if self.headers.get("If-None-Match") == "*" and there:
            return self.reply(412)
        im = self.headers.get("If-Match")
        if im and (not there or etag(open(f, "rb").read()) != im):
            return self.reply(412)
        if not any(path.startswith(c) for c in COLLECTIONS):
            return self.reply(403)
        os.makedirs(os.path.dirname(f), exist_ok=True)
        with open(f, "wb") as out:
            out.write(data)
        self.reply(204 if there else 201, b"", {"ETag": etag(data)})

    def do_DELETE(self):
        if not self.authorised():
            return
        f = file_of(urllib.parse.urlparse(self.path).path)
        if not os.path.isfile(f):
            return self.reply(404)
        im = self.headers.get("If-Match")
        if im and etag(open(f, "rb").read()) != im:
            return self.reply(412)
        os.remove(f)
        self.reply(204)


server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
print(server.server_address[1], flush=True)
threading.Thread(target=server.serve_forever, daemon=True).start()
sys.stdin.read()  # until the test closes it
server.shutdown()

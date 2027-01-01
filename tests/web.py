#!/usr/bin/env python3
"""web.py DIR: pages for the test of the browser, on port 8800, and with certificates nobody trusts on 8843.

What pages and the server notice is written to DIR/log, one line each. Everything on the pages has a fixed place."""
import base64, http.server, pathlib, ssl, subprocess, sys, threading, time, urllib.parse
there = pathlib.Path(sys.argv[1]); log = open(there / "log", "a", buffering=1)
AT = "position:absolute;left:%dpx;top:%dpx;width:%dpx;height:%dpx"
def spot(tag, x, y, w, h, more="", inside=""): return f'<{tag} style="{AT % (x, y, w, h)}" {more}>{inside}</{tag}>'
SAY = "<script>function say(t){fetch('/say?'+encodeURIComponent(t))}</script>"
PAGES = {
    "/": ("Trees & co", "<h1>A page about trees</h1><p>Birch, oak and birch again.</p>"
        + spot("a", 20, 160, 200, 30, "href=/second", "The second page") + spot("a", 240, 160, 200, 30, "href=/second target=_blank", "In a tab of its own")
        + spot("button", 20, 210, 200, 30, "onclick=\"say('answer '+prompt('Your favourite tree?','oak'))\"", "Ask") + spot("button", 240, 210, 200, 30, "onclick=\"alert('Hello <b>there</b>');say('alerted')\"", "Greet")
        + spot("button", 460, 210, 200, 30, "onclick=\"say('sure '+confirm('Really?'))\"", "Confirm")
        + spot("input", 20, 260, 200, 30, "oninput=\"say('typed '+this.value)\" id=field")
        + spot("select", 240, 260, 200, 30, "onchange=\"say('chose '+this.value)\"", "<option>ash<option disabled>none<option>elm<option>yew")
        + spot("input", 460, 260, 260, 30, "type=file onchange=\"this.files[0].text().then(t=>say('file '+this.files[0].name+' '+t))\"")
        + spot("button", 20, 310, 200, 30, "onclick=\"navigator.geolocation.getCurrentPosition(()=>say('place'),e=>say('no place '+e.code))\"", "Where am I")
        + spot("button", 240, 310, 200, 30, "onclick=\"document.documentElement.requestFullscreen().then(()=>setTimeout(()=>say('full '+innerWidth+' '+innerHeight),600))\"", "Full screen")
        + spot("button", 460, 310, 200, 30, "onclick=\"let w=window.open('/second','x','width=300,height=200');say('opened '+!!w)\"", "Open a window")
        + spot("a", 20, 360, 200, 30, "href=/file", "A file") + spot("a", 240, 360, 200, 30, "href=mailto:ana@example.org", "Write to Ana")
        + "<div style='height:3000px'></div><p>The end of the page</p><script>onscroll=()=>{clearTimeout(window.t);t=setTimeout(()=>say('at '+Math.round(scrollY)),200)};onkeydown=e=>{if(e.key=='F2'||e.key=='ArrowDown')say('key '+e.key)};document.cookie='seen=1;max-age=9999'</script>"),
    "/second": ("Second", "<h1>The second page</h1><p>" + "moss " * 20 + "</p>"),
    "/leave": ("Leaving", "<h1>A form</h1>" + spot("input", 20, 260, 200, 30) + "<script>onbeforeunload=e=>{e.preventDefault();return 'x'}</script>"),
    "/dark": ("Colours", "<p id=p></p><script>p.textContent='Likes '+(matchMedia('(prefers-color-scheme: dark)').matches?'dark':'light')+' colours'</script>"),
}
class Answer(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def give(self, body, kind="text/html; charset=utf-8", code=200, **more):
        body = body.encode() if isinstance(body, str) else body
        self.send_response(code); self.send_header("Content-Type", kind); self.send_header("Content-Length", str(len(body)))
        for k, v in more.items(): self.send_header(k.replace("_", "-"), v)
        self.end_headers()
        try: self.wfile.write(body)
        except OSError: pass
    def do_GET(self):
        path, _, query = self.path.partition("?")
        if path == "/say": log.write(urllib.parse.unquote(query) + "\n"); return self.give("")
        log.write(f"GET {path} {self.headers.get('Cookie', '')}\n")
        if path in PAGES: title, body = PAGES[path]; return self.give(f"<!doctype html><title>{title}</title>{SAY}<body style='margin:20px;font-family:sans-serif'>{body}")
        if path == "/file": return self.give("leaves\n" * 1000, "application/octet-stream", Content_Disposition='attachment; filename="../lea ves.txt"')
        if path == "/slow":
            self.send_response(200); self.send_header("Content-Type", "application/octet-stream"); self.send_header("Content-Length", "50000000"); self.end_headers()
            try:
                for _ in range(600): self.wfile.write(b"x" * 20000); time.sleep(0.1)
            except OSError: log.write("slow was stopped\n")
            return
        if path == "/locked":
            if self.headers.get("Authorization") == "Basic " + base64.b64encode(b"ana:sesame").decode(): return self.give("<title>Inside</title><h1>You are in</h1>")
            return self.give("no", code=401, WWW_Authenticate='Basic realm="The shed"')
        self.give("<title>Nothing</title>Nothing here", code=404)
subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", there / "key", "-out", there / "cert", "-days", "9", "-subj", "/CN=localhost", "-addext", "subjectAltName=DNS:localhost"], check=True, capture_output=True)
safe = http.server.ThreadingHTTPServer(("127.0.0.1", 8843), Answer)
c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); c.load_cert_chain(there / "cert", there / "key"); safe.socket = c.wrap_socket(safe.socket, server_side=True)
threading.Thread(target=safe.serve_forever, daemon=True).start()
http.server.ThreadingHTTPServer(("127.0.0.1", 8800), Answer).serve_forever()

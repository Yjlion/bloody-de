"""A stand-in for greetd: tests/greetd.py SOCKET LOG. Accepts "ana" with the password "secret"."""
import json, os, socket, struct, sys

path, log = sys.argv[1:]
server = socket.socket(socket.AF_UNIX)
server.bind(path)
server.listen()


def serve(c):
    user = None
    ready = False

    def send(**m):
        b = json.dumps(m).encode()
        c.sendall(struct.pack("=I", len(b)) + b)

    while True:
        head = c.recv(4, socket.MSG_WAITALL)
        if len(head) < 4:
            return
        m = json.loads(c.recv(struct.unpack("=I", head)[0], socket.MSG_WAITALL))
        with open(log, "a") as f:
            f.write(json.dumps(m, ensure_ascii=False) + "\n")
        kind = m["type"]
        if kind == "create_session":
            if user:
                send(type="error", error_type="error", description="a session is already being configured")
                continue
            user, ready = m["username"], False
            send(type="auth_message", auth_message_type="secret", auth_message="Password: ")
        elif kind == "post_auth_message_response":
            if user == "ana" and m.get("response") == "secret":
                ready = True
                send(type="success")
            else:
                user = None
                send(type="error", error_type="auth_error", description="pam: no")
        elif kind == "cancel_session":
            user = None
            send(type="success")
        elif kind == "start_session" and ready:
            send(type="success")
        else:
            send(type="error", error_type="error", description="not now")


while True:
    serve(server.accept()[0])

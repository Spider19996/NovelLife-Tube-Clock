#!/usr/bin/env python3
"""Puts a new Wi-Fi network into the clock over USB, in a small window.

    python3 tools/set_wifi.py

The clock saves the network itself and restarts to join it, see src/USBSetup.cpp. Its other settings stay as
they are. The password only goes to the clock: it isn't stored or shown anywhere. Linux only, and only needs
Python's standard library with tkinter.
"""
import glob
import os
import queue
import select
import termios
import threading
import time

CLOCK_USB_ID = ("1a86", "7523")  # Its CH340 USB chip, which other devices have too, so it's asked as well


class Problem(Exception):
    """Something to tell the user"""


def usb_ports():
    for path in sorted(glob.glob("/sys/class/tty/ttyUSB*")):
        # The USB device is a few directories above the port
        folder = os.path.realpath(path)
        while folder != "/" and not os.path.exists(folder + "/idVendor"):
            folder = os.path.dirname(folder)
        try:
            usb_id = tuple(open(f"{folder}/{name}").read().strip() for name in ("idVendor", "idProduct"))
        except OSError:
            continue
        if usb_id == CLOCK_USB_ID:
            yield "/dev/" + os.path.basename(path)


class Port:
    def __init__(self, path):
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        self.received = b""
        attributes = termios.tcgetattr(self.fd)
        control = termios.CS8 | termios.CREAD | termios.CLOCAL
        attributes[:6] = [0, 0, control, 0, termios.B115200, termios.B115200]
        termios.tcsetattr(self.fd, termios.TCSANOW, attributes)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        os.close(self.fd)

    def ask(self, request, seconds, answers=("connected", "not")):
        """Sends a line and returns the clock's answer that starts with one of answers, or None"""
        self.received = b""
        # The first line end is for whatever the clock received before
        os.write(self.fd, b"\n" + request.encode() + b"\n")
        end = time.monotonic() + seconds
        while (left := end - time.monotonic()) > 0:
            if not select.select([self.fd], [], [], left)[0]:
                break
            data = os.read(self.fd, 1024)
            if not data:
                raise OSError("unplugged")
            self.received += data
            *lines, self.received = self.received.split(b"\n")
            for line in lines:
                words = line.decode(errors="replace").split()
                # An earlier question's answer can still come in, as the clock is slow to answer while it connects
                if len(words) > 1 and words[0] == "wifi:" and words[1] in answers:
                    return " ".join(words[1:])
        return None


def wait_for(port, request, seconds, wanted=lambda answer: True):
    """Asks until there's an answer that's wanted, as the clock doesn't answer while it starts"""
    end = time.monotonic() + seconds
    answer = None
    while time.monotonic() < end:
        answer = port.ask(request, 2) or answer
        if answer and wanted(answer):
            break
        time.sleep(0.5)
    return answer


def check(name, password):
    if not name:
        raise Problem("Bitte den Namen des WLANs eingeben.")
    if len(name.encode()) > 32 or any(c < " " for c in name):
        raise Problem("Der WLAN-Name darf höchstens 32 Zeichen haben.")
    key = len(password) == 64 and all(c in "0123456789abcdefABCDEF" for c in password)
    if password and not key and not (8 <= len(password) <= 63 and all(" " <= c <= "~" for c in password)):
        raise Problem("Das Passwort muss 8 bis 63 Zeichen haben, ohne Umlaute.")


def set_wifi(name, password, say):
    """Returns the clock's address in the new network"""
    check(name, password)

    say("Suche die Uhr …")
    ports = list(usb_ports())
    if not ports:
        raise Problem("Keine Uhr gefunden. Ist sie per USB angeschlossen?")

    for path in ports:
        try:
            with Port(path) as port:
                if wait_for(port, "wifi?", 45 if len(ports) == 1 else 15) is None:
                    continue

                say("Schreibe das WLAN in die Uhr …")
                if port.ask(f"wifi\t{name}\t{password}", 30, ("saved", "refused")) != "saved":
                    raise Problem("Die Uhr hat das WLAN nicht angenommen.")

                say("Gespeichert. Die Uhr startet neu und verbindet sich …")
                time.sleep(3)
                answer = wait_for(port, "wifi?", 60, lambda answer: answer.startswith("connected "))
                if not answer or not answer.startswith("connected "):
                    raise Problem("Gespeichert, aber die Uhr kommt nicht ins WLAN. Stimmen Name und Passwort?")
                return answer.split()[1]
        except PermissionError:
            raise Problem(f"Kein Zugriff auf {path}. Dein Benutzer muss in der Gruppe „dialout“ sein.")
        except OSError:
            raise Problem("Die Verbindung zur Uhr ist abgebrochen. Steckt das Kabel richtig?")

    raise Problem("Die Uhr antwortet nicht. Dafür braucht sie die Firmware ab Version 1.0.0.")


def main():
    import tkinter as tk

    black, card, text, dim, accent = "#000000", "#141414", "#eeeeee", "#999999", "#4da3ff"
    red, green = "#ff6b6b", "#5fd38d"
    messages = queue.Queue()  # tkinter can only be used from the main thread

    window = tk.Tk()
    window.title("WLAN der Uhr ändern")
    window.configure(bg=black, padx=24, pady=20)
    window.resizable(False, False)

    def entry(label, **options):
        tk.Label(window, text=label, bg=black, fg=dim, anchor="w").pack(fill="x", pady=(0, 4))
        field = tk.Entry(window, width=34, bg=card, fg=text, insertbackground=text, relief="flat",
                         highlightthickness=1, highlightbackground="#333333", highlightcolor=accent, **options)
        field.pack(fill="x", ipady=6, pady=(0, 12))
        return field

    name = entry("WLAN-Name")
    password = entry("Passwort", show="•")

    shown = tk.BooleanVar()
    tk.Checkbutton(window, text="Passwort anzeigen", variable=shown, bg=black, fg=dim, selectcolor=card,
                   activebackground=black, activeforeground=text, highlightthickness=0, bd=0,
                   command=lambda: password.config(show="" if shown.get() else "•")).pack(anchor="w", pady=(0, 14))

    def work(*network):
        try:
            address = set_wifi(*network, lambda message: messages.put((message, dim, False)))
            messages.put((f"Fertig. Die Uhr ist verbunden: http://{address}", green, True))
        except Problem as problem:
            messages.put((str(problem), red, True))

    def start(_event=None):
        if button["state"] == "normal":
            button.config(state="disabled")
            threading.Thread(target=work, args=(name.get(), password.get()), daemon=True).start()

    button = tk.Button(window, text="In die Uhr schreiben", command=start, bg=accent, fg=black, relief="flat",
                       activebackground="#7dbcff", activeforeground=black, disabledforeground="#555555",
                       highlightthickness=0, pady=8)
    button.pack(fill="x")
    status = tk.Label(window, text="Uhr per USB anschließen.", bg=black, fg=dim, wraplength=300,
                      justify="left", anchor="nw", height=3)
    status.pack(fill="x", pady=(14, 0))

    def update():
        while not messages.empty():
            message, color, done = messages.get()
            status.config(text=message, fg=color)
            if done:
                button.config(state="normal")
        window.after(100, update)

    window.bind("<Return>", start)
    name.focus()
    update()
    window.mainloop()


if __name__ == "__main__":
    main()

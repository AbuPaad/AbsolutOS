#!/usr/bin/env python3
"""
usb_sync.py — PC host tool for AbsolutOS USB Mode (Settings -> USB Mode).

Talks to the calculator over USB CDC Serial (115200 baud) to list, read,
write, and delete files on LittleFS, inspect config, and set AI/Wolfram
API keys.

Requires: pip install pyserial

Examples:
  python tools/usb_sync.py --port COM5 ping
  python tools/usb_sync.py --port COM5 info
  python tools/usb_sync.py --port COM5 ls /
  python tools/usb_sync.py --port COM5 get /settings.dat settings.dat
  python tools/usb_sync.py --port COM5 put openai.json /ai/openai/config.json
  python tools/usb_sync.py --port COM5 keys
  python tools/usb_sync.py --port COM5 setkey openai sk-...
  python tools/usb_sync.py --port COM5 shell
"""
import argparse
import base64
import sys

try:
    import serial
except ImportError:
    serial = None


def open_port(port: str, baud: int):
    if serial is None:
        sys.exit("pyserial not installed. Run: pip install pyserial")
    ser = serial.Serial(port, baudrate=baud, timeout=2.0)
    ser.reset_input_buffer()
    return ser


def send_cmd(ser, cmd: str):
    ser.write((cmd.strip() + "\n").encode("utf-8"))
    ser.flush()
    lines = []
    while True:
        raw = ser.readline()
        if not raw:
            break
        line = raw.decode("utf-8", errors="replace").rstrip("\r\n")
        if not line:
            continue
        lines.append(line)
        if line.startswith("OK") or line.startswith("ERR"):
            break
    return lines


def main():
    ap = argparse.ArgumentParser(description="AbsolutOS USB Mode LittleFS & Config tool")
    ap.add_argument("--port", required=True, help="Serial port (e.g. COM5 or /dev/ttyACM0)")
    ap.add_argument("--baud", type=int, default=115200)
    sub = ap.add_subparsers(dest="cmd", required=True)

    sub.add_parser("ping")
    sub.add_parser("info")
    p_ls = sub.add_parser("ls")
    p_ls.add_argument("path", nargs="?", default="/")

    p_get = sub.add_parser("get")
    p_get.add_argument("remote")
    p_get.add_argument("local", nargs="?")

    p_put = sub.add_parser("put")
    p_put.add_argument("local")
    p_put.add_argument("remote")

    p_rm = sub.add_parser("rm")
    p_rm.add_argument("remote")

    sub.add_parser("keys")

    p_sk = sub.add_parser("setkey")
    p_sk.add_argument("provider", help="openai | anthropic | gemini | wolfram")
    p_sk.add_argument("key")

    sub.add_parser("shell")

    args = ap.parse_args()
    ser = open_port(args.port, args.baud)

    if args.cmd in ("ping", "info", "keys"):
        for l in send_cmd(ser, f"USB {args.cmd.upper()}"):
            print(l)
    elif args.cmd == "ls":
        for l in send_cmd(ser, f"USB LS {args.path}"):
            print(l)
    elif args.cmd == "rm":
        for l in send_cmd(ser, f"USB RM {args.remote}"):
            print(l)
    elif args.cmd == "setkey":
        for l in send_cmd(ser, f"USB SETKEY {args.provider} {args.key}"):
            print(l)
    elif args.cmd == "get":
        lines = send_cmd(ser, f"USB GET {args.remote}")
        data_line = next((l for l in lines if l.startswith("DATA ")), None)
        if not data_line:
            print("\n".join(lines), file=sys.stderr)
            sys.exit(1)
        _, _sz, b64 = data_line.split(" ", 2)
        raw = base64.b64decode(b64)
        if args.local:
            open(args.local, "wb").write(raw)
            print(f"Saved {len(raw)} bytes -> {args.local}")
        else:
            sys.stdout.buffer.write(raw)
    elif args.cmd == "put":
        raw = open(args.local, "rb").read()
        chunk_sz = 1500  # ~2000 chars base64 per line (< 4096 buffer)
        if len(raw) == 0:
            print("\n".join(send_cmd(ser, f"USB PUT {args.remote} ")))
        else:
            for off in range(0, len(raw), chunk_sz):
                op = "PUT" if off == 0 else "APPEND"
                b64 = base64.b64encode(raw[off:off + chunk_sz]).decode("ascii")
                res = send_cmd(ser, f"USB {op} {args.remote} {b64}")
                if not res or res[-1].startswith("ERR"):
                    print("\n".join(res), file=sys.stderr)
                    sys.exit(1)
            print(f"Uploaded {len(raw)} bytes -> {args.remote}")
    elif args.cmd == "shell":
        print("AbsolutOS USB shell (Ctrl+C to quit)")
        while True:
            try:
                line = input("usb> ").strip()
            except (EOFError, KeyboardInterrupt):
                break
            if not line:
                continue
            for l in send_cmd(ser, line):
                print(l)


if __name__ == "__main__":
    main()

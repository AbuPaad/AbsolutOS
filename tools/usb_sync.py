#!/usr/bin/env python3
"""
usb_sync.py — PC host tool for AbsolutOS USB Mode (Settings -> USB Mode).

Talks to the calculator over USB CDC Serial (115200 baud) to list, read,
write, and delete files on LittleFS, inspect config, and set AI/Wolfram
API keys.

Requires: pip install pyserial

Port may be given with --port, or omitted to auto-find the device by USB
product string (default "NumOS") with a confirming PING.

Examples:
  python tools/usb_sync.py ping
  python tools/usb_sync.py --port COM5 caps
  python tools/usb_sync.py exports
  python tools/usb_sync.py sync numos_exports   # pull + verify CRC + ACK
  python tools/usb_sync.py info
  python tools/usb_sync.py --port COM5 ls /
  python tools/usb_sync.py --port COM5 get /settings.dat settings.dat
  python tools/usb_sync.py --port COM5 put openai.json /ai/openai/config.json
  python tools/usb_sync.py --port COM5 keys
  python tools/usb_sync.py --port COM5 setkey openai sk-...
  python tools/usb_sync.py --port COM5 shell
"""
import argparse
import base64
import os
import sys
import zlib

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


def ping_mode(ser):
    """Return 'usb' | 'normal' | None from a PING. PING is the one command the
    device answers even outside USB Mode, so a host can find the sync port."""
    for line in send_cmd(ser, "USB PING"):
        if line.startswith("OK PONG"):
            for tok in line.split():
                if tok.startswith("mode="):
                    return tok.split("=", 1)[1]
            return "usb"  # proto<2 PONG without a token
        if line.startswith("ERR"):
            return None
    return None


def fetch(ser, remote):
    """GET a file, returning (raw_bytes, crc32). Exits on device error."""
    lines = send_cmd(ser, f"USB GET {remote}")
    data_line = next((l for l in lines if l.startswith("DATA ")), None)
    if not data_line:
        sys.exit("\n".join(lines) or f"GET {remote}: no DATA")
    _, size, b64 = data_line.split(" ", 2)
    raw = base64.b64decode(b64)
    if len(raw) != int(size):
        sys.exit(f"{remote}: short read ({len(raw)} != {size})")
    return raw, zlib.crc32(raw) & 0xFFFFFFFF


def parse_exports(ser):
    """EXPORTS -> list of (seq, size, crc32, name)."""
    items = []
    for line in send_cmd(ser, "USB EXPORTS"):
        if line.startswith("EXPORT "):
            parts = line.split()
            # EXPORT <seq> <size> <crc32hex> <file>
            if len(parts) >= 5:
                items.append((int(parts[1]), int(parts[2]),
                              int(parts[3], 16), parts[4]))
    return items


def open_discovered(product: str):
    """Find the NumOS sync port by USB product string, confirming with PING.
    Avoids poking every COM device: only ports whose descriptor matches are
    probed, and only the one that answers PING is kept."""
    if serial is None:
        sys.exit("pyserial not installed. Run: pip install pyserial")
    from serial.tools import list_ports
    for p in list_ports.comports():
        if not p.product or product.lower() not in p.product.lower():
            continue
        try:
            ser = serial.Serial(p.device, baudrate=115200, timeout=1.5)
        except Exception:
            continue
        ser.reset_input_buffer()
        if ping_mode(ser) is not None:
            return ser
        ser.close()
    sys.exit(f"No NumOS device answered PING (product match {product!r}). Pass --port.")


def main():
    ap = argparse.ArgumentParser(description="AbsolutOS USB Mode LittleFS & Config tool")
    ap.add_argument("--port", help="Serial port (e.g. COM5 or /dev/ttyACM0); omit to auto-find by product")
    ap.add_argument("--product", default="NumOS", help="USB product substring for auto-discovery")
    ap.add_argument("--baud", type=int, default=115200)
    sub = ap.add_subparsers(dest="cmd", required=True)

    sub.add_parser("ping")
    sub.add_parser("caps")
    sub.add_parser("info")
    sub.add_parser("exports")
    p_ack = sub.add_parser("ack")
    p_ack.add_argument("seq", type=int)
    p_sync = sub.add_parser("sync", help="pull all /export docs, verify, then ACK")
    p_sync.add_argument("outdir", nargs="?", default="numos_exports")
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
    ser = open_port(args.port, args.baud) if args.port else open_discovered(args.product)

    if args.cmd in ("ping", "caps", "info", "keys", "exports"):
        for l in send_cmd(ser, f"USB {args.cmd.upper()}"):
            print(l)
    elif args.cmd == "ack":
        for l in send_cmd(ser, f"USB ACK {args.seq}"):
            print(l)
    elif args.cmd == "sync":
        mode = ping_mode(ser)
        if mode is None:
            sys.exit("Device did not answer PING")
        if mode != "usb":
            sys.exit("USB Mode is off on the device (PING mode=%s). Enable it and retry." % mode)
        for l in send_cmd(ser, "USB CAPS"):
            print(l)
        os.makedirs(args.outdir, exist_ok=True)
        pulled = 0
        for seq, size, crc, name in parse_exports(ser):
            raw, got = fetch(ser, name)
            if len(raw) != size or got != crc:
                print(f"e{seq}: BAD (size {len(raw)}/{size}, crc {got:08x}/{crc:08x}); not ACKed",
                      file=sys.stderr)
                continue
            dest = os.path.join(args.outdir, name)
            open(dest, "wb").write(raw)
            send_cmd(ser, f"USB ACK {seq}")
            print(f"e{seq}: ok {len(raw)} bytes crc={got:08x} -> {dest}")
            pulled += 1
        print(f"Pulled {pulled} export(s) into {args.outdir}")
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

"""Ретранслятор виводу PS2Link (UDP :18194) з Windows у WSL.

PS2Link шле вивід консолі (printf, повідомлення завантажувача) UDP-пакетами на адресу ПК 192.168.1.1:18194 —
це адаптер Windows, тож у WSL (режим NAT) пакети самі не потрапляють. Скрипт запускається **Python для Windows**,
слухає 0.0.0.0:18194, дописує кожен пакет у журнал і пересилає його на WSL:18194, де його друкує ps2client.

    python.exe -I udp_relay.py <IP eth0 у WSL> <файл журналу>

IP WSL: `ip -4 addr show eth0` у WSL. Налаштування мережі — docs/TOOLS.md, розділ 4.
"""
import socket
import sys


def main():
    wsl_ip, log = sys.argv[1], sys.argv[2]
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("0.0.0.0", 18194))
    out = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    with open(log, "ab", buffering=0) as f:
        f.write(b"[relay] listening\n")
        while True:
            data, _ = s.recvfrom(65536)
            f.write(data)
            out.sendto(data, (wsl_ip, 18194))


if __name__ == "__main__":
    main()

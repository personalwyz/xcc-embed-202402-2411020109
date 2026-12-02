#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
串口探测：逐个打开所有 COM 口，读 2 秒，报告哪一个真的在发协议数据。

用法:  py find_port.py
       py find_port.py --seconds 3
"""
import argparse
import time

import serial
from serial.tools import list_ports


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, default=2.0, help="每个口读取时长")
    ap.add_argument("--baud", type=int, default=115200)
    args = ap.parse_args()

    ports = [p for p in list_ports.comports()]
    if not ports:
        print("没有检测到任何串口")
        return

    found = []
    print("逐个探测（每个口 %.1f 秒）...\n" % args.seconds)
    for p in ports:
        dev = p.device
        desc = (p.description or "")[:38]
        try:
            s = serial.Serial(dev, args.baud, timeout=0.2)
        except Exception as exc:
            print("%-6s %-38s  打开失败: %s" % (dev, desc, str(exc)[:50]))
            continue

        t0 = time.time()
        buf = b""
        try:
            while time.time() - t0 < args.seconds:
                buf += s.read(128)
                if b"\n" in buf:
                    break
        finally:
            try:
                s.close()
            except Exception:
                pass

        if buf:
            text = buf.decode("ascii", "replace").replace("\r", "").replace("\n", " | ")
            print("%-6s %-38s  >>> 有数据: %s" % (dev, desc, text[:90]))
            found.append((dev, text))
        else:
            print("%-6s %-38s  无数据" % (dev, desc))

    print("\n" + "=" * 60)
    if not found:
        print("所有串口都没有收到数据。可能原因：")
        print("  1) COM 号冲突（例如虚拟串口与开发板同名），实际打开的不是开发板")
        print("  2) 设备端 USART1 未连到 USB 桥（P5 跳线）")
        print("  3) 固件未运行或停在断点")
        print("  4) 串口被其它程序占用")
    else:
        for dev, text in found:
            print("可用端口: %s   首条数据: %s" % (dev, text[:60]))
        print("\n启动命令:  py server.py --port %s" % found[0][0])


if __name__ == "__main__":
    main()

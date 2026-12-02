#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
UartDhtWeb host gateway  --  serial -> cache -> HTTP :8765 -> browser

设备端文本协议 (USART1, 115200 8N1, LF 结尾)
    上电      Hello World
    每字节    ACK,<n>
    有效采样  ENV,<seq>,<temp>,<hum>,OK     例 ENV,12,14.2,58.0,OK
    采样失败  ERR,DHT11,<code>              code 1 超时 / 2 脉宽 / 3 校验
    校时结果  TIME,OK  /  TIME,INVALID
    下行校时  7 字节二进制: 年%100,月,日,星期,时,分,秒  (无帧头)

用法:
    py -m pip install -r requirements.txt
    py server.py --list
    py server.py --port COM5
    py server.py --port COM5 --http-port 8765

注意: 运行本服务前关闭串口助手，一个 COM 只能被一个程序占用。
"""

import argparse
import datetime
import json
import math
import os
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    print("缺少 pyserial，请先执行: py -m pip install pyserial")
    sys.exit(1)

HERE = os.path.dirname(os.path.abspath(__file__))
STATIC_DIR = os.path.join(HERE, "static")

STALE_SEC = 7.0          # 超过 7 秒没有新的有效样本 -> 过期
HISTORY_MAX = 180        # 历史样本上限（内存，重启清空）
SYNC_TIMEOUT = 3.0       # 整个校时事务（探测+补齐+实际包）共用 3 秒
PROBE_BYTE = 0xFF        # 每字段都非法，探测不会写入混合日期


# --------------------------------------------------------------------------- #
#  串口链路 + 缓存 + 校时事务
# --------------------------------------------------------------------------- #
class Link:
    def __init__(self, baud=115200):
        self.baud = baud
        self.ser = None
        self.port = ""
        self.running = True
        self.connected = False
        self.buf = b""

        self.wlock = threading.RLock()    # 保护 ser.write
        self.dlock = threading.RLock()    # 保护缓存
        self.cond = threading.Condition() # 校时事务事件通知
        self.txn = None
        self.sync_busy = False

        # 缓存状态
        self.latest = None                # {temp, hum, seq, rx_ts}
        self.last_valid_ts = 0.0
        self.history = []                 # [{t, temp, hum}] <= 180
        self.sensor_status = "wait"       # wait / ok / err
        self.last_error = None
        self.boot_count = 0
        self.rx_lines = 0
        self.ack_last = None
        self.sync = {"state": "idle", "msg": "", "ts": 0.0}

    # ---------------- 串口开关 ----------------
    def open(self, port):
        self.port = port
        try:
            self.ser = serial.Serial(port, self.baud, timeout=0.2)
            self.connected = True
            self.buf = b""
            print("[link] 已打开 %s @ %d" % (port, self.baud))
            return True
        except Exception as exc:
            self.ser = None
            self.connected = False
            print("[link] 打开 %s 失败: %s" % (port, exc))
            return False

    def close(self):
        with self.wlock:
            if self.ser is not None:
                try:
                    self.ser.close()
                except Exception:
                    pass
            self.ser = None
        self.connected = False

    def write(self, data):
        with self.wlock:
            if self.ser is None or not self.connected:
                raise IOError("串口未连接")
            self.ser.write(data)
            self.ser.flush()

    # ---------------- 后台读取 ----------------
    def reader_loop(self):
        while self.running:
            if not self.connected:
                time.sleep(0.5)
                if self.port:
                    self.open(self.port)
                continue
            try:
                chunk = self.ser.read(256)
            except Exception as exc:
                print("[link] 读取异常: %s" % exc)
                self.close()
                continue
            if not chunk:
                continue
            self.buf += chunk
            while b"\n" in self.buf:
                raw, self.buf = self.buf.split(b"\n", 1)
                line = raw.decode("ascii", "ignore").strip(" \r")
                if line:
                    self.rx_lines += 1
                    self.on_line(line)

    # ---------------- 行解析 ----------------
    def on_line(self, line):
        if line.startswith("ENV,"):
            parts = line.split(",")
            if len(parts) < 5 or parts[4] != "OK":
                return
            try:
                seq = int(parts[1])
                temp = float(parts[2])
                hum = float(parts[3])
            except ValueError:
                return
            # 有限数与合理范围检查，避免 nan / 异常值进入界面
            if not (math.isfinite(temp) and math.isfinite(hum)):
                return
            if not (-40.0 <= temp <= 80.0 and 0.0 <= hum <= 100.0):
                return
            now = time.time()
            with self.dlock:
                self.latest = {"temp": temp, "hum": hum, "seq": seq, "rx_ts": now}
                self.last_valid_ts = now
                self.sensor_status = "ok"
                self.last_error = None
                self.history.append({"t": now, "temp": temp, "hum": hum})
                if len(self.history) > HISTORY_MAX:
                    self.history = self.history[-HISTORY_MAX:]

        elif line.startswith("ERR,"):
            parts = line.split(",")
            with self.dlock:
                self.sensor_status = "err"
                self.last_error = parts[-1] if len(parts) >= 3 else "?"
            # 关键：不更新 latest / last_valid_ts，旧读数与旧时间必须保留

        elif line.startswith("ACK,"):
            try:
                self.ack_last = int(line.split(",", 1)[1])
            except ValueError:
                pass
            with self.cond:
                if self.txn is not None and self.txn["active"]:
                    self.txn["acks"] += 1
                    self.cond.notify_all()

        elif line.startswith("TIME,"):
            res = line.split(",", 1)[1].strip().lower()
            with self.cond:
                if self.txn is not None and self.txn["active"]:
                    self.txn["times"].append((self.txn["acks"], res))
                    self.cond.notify_all()

        elif line.startswith("Hello"):
            with self.dlock:
                self.boot_count += 1
                self.sync = {"state": "idle", "msg": "设备已复位，旧校时结果清除",
                             "ts": time.time()}
            print("[link] 设备启动消息 #%d" % self.boot_count)

    # ---------------- 校时事务 ----------------
    def do_sync(self):
        """0xFF 探测 -> 观察 INVALID 落在第几个 ACK -> 补齐边界 -> 真实 7 字节 -> 等 TIME"""
        now = datetime.datetime.now()
        payload = bytes([
            now.year % 100, now.month, now.day,
            now.isoweekday(), now.hour, now.minute, now.second
        ])
        txn = {"active": True, "acks": 0, "times": []}
        with self.cond:
            self.txn = txn
        deadline = time.time() + SYNC_TIMEOUT
        try:
            # 1) 发 7 个 0xFF 探测
            self.write(bytes([PROBE_BYTE]) * 7)

            # 2) 等第一个 INVALID，位置 N = 当时的 ACK 条数
            n_pos = None
            with self.cond:
                while time.time() < deadline:
                    inv = [t for t in txn["times"] if t[1] == "invalid"]
                    if inv:
                        n_pos = inv[0][0]
                        break
                    self.cond.wait(0.05)
            if n_pos is None:
                return {"state": "timeout", "msg": "探测包未返回 TIME,INVALID"}

            # 3) 主芯片随后又收了 (7-N) 个字节，补发 N mod 7 个清空边界
            pad = n_pos % 7
            if pad:
                with self.cond:
                    n_inv_before = len([t for t in txn["times"] if t[1] == "invalid"])
                self.write(bytes([PROBE_BYTE]) * pad)
                with self.cond:
                    t0 = time.time()
                    while time.time() < deadline and (time.time() - t0) < 0.4:
                        n_inv_now = len([t for t in txn["times"] if t[1] == "invalid"])
                        if n_inv_now > n_inv_before:
                            break
                        self.cond.wait(0.03)

            # 4) 边界已对齐，只采用实际日期包的结果
            with self.cond:
                base = txn["acks"]
                txn["times"] = []
            self.write(payload)

            # 5) 等实际包的 TIME
            with self.cond:
                while time.time() < deadline:
                    for ac, res in txn["times"]:
                        # 第 7 字节处理完才触发校验；用 base+6 兼容错位时提前触发，
                        # 同时排除补齐阶段迟到的 INVALID
                        if ac >= base + 6:
                            return {
                                "state": "ok" if res == "ok" else "invalid",
                                "msg": "TIME,%s @ACK%d" % (res.upper(), ac),
                                "payload": payload.hex(" ").upper(),
                                "probe_n": n_pos,
                                "pad": pad,
                            }
                    self.cond.wait(0.05)
            return {"state": "timeout", "msg": "实际日期包未返回 TIME"}

        except Exception as exc:
            return {"state": "error", "msg": str(exc)}

        finally:
            with self.cond:
                txn["active"] = False
                self.txn = None

    # ---------------- 快照给网页 ----------------
    def snapshot(self):
        now = time.time()
        with self.dlock:
            latest = dict(self.latest) if self.latest else None
            last_valid = self.last_valid_ts
            history = list(self.history[-HISTORY_MAX:])
            sensor_status = self.sensor_status
            last_error = self.last_error
            boot_count = self.boot_count
            ack_last = self.ack_last
            rx_lines = self.rx_lines

        # 从未有过有效样本也算“过期”，界面用 sensor_status 区分原因
        stale = (latest is None) or ((now - last_valid) > STALE_SEC)

        data = {
            "connected": self.connected,
            "port": self.port,
            "stale": bool(stale),
            "sensor_status": sensor_status,
            "last_error": last_error,
            "boot_count": boot_count,
            "rx_lines": rx_lines,
            "ack_last": ack_last,
            "sync": self.sync,
            "server_time": datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
            "stale_sec": STALE_SEC,
        }
        if latest:
            data.update({
                "temp": latest["temp"],
                "hum": latest["hum"],
                "seq": latest["seq"],
                "rx_time": datetime.datetime.fromtimestamp(latest["rx_ts"]).strftime("%H:%M:%S"),
                "age_sec": round(now - last_valid, 1),
            })
        else:
            data.update({"temp": None, "hum": None, "seq": None,
                         "rx_time": None, "age_sec": None})

        base_t = history[0]["t"] if history else now
        data["history"] = [
            {"dt": round(h["t"] - base_t, 1), "temp": h["temp"], "hum": h["hum"]}
            for h in history
        ]
        return data


# --------------------------------------------------------------------------- #
#  HTTP 服务
# --------------------------------------------------------------------------- #
LINK = None


class Handler(BaseHTTPRequestHandler):
    server_version = "UartDhtWeb/1.0"
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        pass  # 静默，避免每秒轮询刷屏

    def _emit(self, code, body, ctype="application/json; charset=utf-8"):
        if isinstance(body, (dict, list)):
            body = json.dumps(body, ensure_ascii=False).encode("utf-8")
        elif isinstance(body, str):
            body = body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Access-Control-Allow-Origin", "*")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        path = self.path.split("?", 1)[0]
        if path in ("/", "/index.html"):
            fp = os.path.join(STATIC_DIR, "index.html")
            try:
                with open(fp, "rb") as fh:
                    self._emit(200, fh.read(), "text/html; charset=utf-8")
            except OSError:
                self._emit(500, {"error": "static/index.html 不存在"}, "application/json")
        elif path == "/api/data":
            self._emit(200, LINK.snapshot())
        else:
            self._emit(404, {"error": "not found"})

    def do_POST(self):
        path = self.path.split("?", 1)[0]
        length = int(self.headers.get("Content-Length") or 0)
        if length:
            self.rfile.read(length)

        if path != "/api/sync":
            self._emit(404, {"error": "not found"})
            return
        if not LINK.connected:
            self._emit(503, {"queued": False, "error": "串口未连接"})
            return
        if LINK.sync_busy:
            self._emit(409, {"queued": False, "error": "已有校时事务在进行"})
            return

        LINK.sync_busy = True
        LINK.sync = {"state": "queued", "msg": "已排队，等待串口事务结果", "ts": time.time()}
        threading.Thread(target=self._run_sync, daemon=True).start()
        # 202 = 只表示排队，不代表校时成功
        self._emit(202, {"queued": True,
                         "message": "已排队；结果请轮询 /api/data 的 sync 字段"})

    def _run_sync(self):
        try:
            result = LINK.do_sync()
            LINK.sync = {"state": result.get("state", "error"),
                         "msg": result.get("msg", ""),
                         "ts": time.time()}
            print("[sync] state=%s msg=%s payload=%s"
                  % (result.get("state"), result.get("msg"), result.get("payload", "")))
        finally:
            LINK.sync_busy = False


# --------------------------------------------------------------------------- #
#  入口
# --------------------------------------------------------------------------- #
def main():
    global LINK

    ap = argparse.ArgumentParser(description="UartDhtWeb serial->HTTP gateway")
    ap.add_argument("--list", action="store_true", help="列出可用串口")
    ap.add_argument("--port", default=None, help="串口名，例如 COM5")
    ap.add_argument("--baud", type=int, default=115200, help="波特率，默认 115200")
    ap.add_argument("--http-port", type=int, default=8765, help="HTTP 端口，默认 8765")
    args = ap.parse_args()

    if args.list:
        ports = list(list_ports.comports())
        if not ports:
            print("没有检测到串口")
        for p in ports:
            print("%-8s %s" % (p.device, p.description))
        return

    if not args.port:
        print("请用 --port 指定串口（--list 可查看），例如: py server.py --port COM5")
        return

    LINK = Link(baud=args.baud)
    if not LINK.open(args.port):
        print("首次打开失败，后台会持续重试（检查 COM 号是否被串口助手占用）")
    threading.Thread(target=LINK.reader_loop, daemon=True).start()

    srv = ThreadingHTTPServer(("0.0.0.0", args.http_port), Handler)
    print("[http] 监听 0.0.0.0:%d" % args.http_port)
    print("[http] 本机浏览器 : http://127.0.0.1:%d/" % args.http_port)
    print("[http] 手机浏览器 : http://<电脑局域网IP>:%d/" % args.http_port)
    print("[http] Ctrl+C 停止")
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        print("\n[main] 正在停止...")
    finally:
        LINK.running = False
        LINK.close()
        srv.shutdown()


if __name__ == "__main__":
    main()

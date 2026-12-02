#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
离线自检 —— 不接硬件，用软件模拟设备端行为，验证上位机逻辑。

覆盖:
  1. ENV 解析与缓存更新
  2. ERR 不刷新最后有效时间（保留旧读数）
  3. 7 秒过期判定
  4. 历史最多 180 条
  5. 校时重同步：接收端 0..6 字节六种非零偏移 + 零偏移全部恢复
  6. 999/非法完整包返回 TIME,INVALID

运行:  py selftest.py
"""

import os
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import server  # noqa: E402


class FakeDevice:
    """设备端行为模型: 每字节回 ACK, 满 7 字节做范围检查后回 TIME。"""

    def __init__(self, pos=0):
        self.pos = pos
        self.ack = 0
        self.packet = [0] * 7

    def feed(self, data):
        out = []
        for b in data:
            self.ack = (self.ack + 1) % 256
            out.append("ACK,%d" % self.ack)
            self.packet[self.pos] = b
            self.pos += 1
            if self.pos >= 7:
                self.pos = 0
                p = self.packet
                ok = (p[0] <= 99 and 1 <= p[1] <= 12 and 1 <= p[2] <= 31
                      and 1 <= p[3] <= 7 and p[4] <= 23 and p[5] <= 59 and p[6] <= 59)
                out.append("TIME,OK" if ok else "TIME,INVALID")
        return out


def make_link(dev, delay=0.001):
    link = server.Link()
    link.connected = True
    link.port = "FAKE"

    def fake_write(data):
        lines = dev.feed(bytes(data))

        def replay():
            for ln in lines:
                time.sleep(delay)
                link.on_line(ln)

        threading.Thread(target=replay, daemon=True).start()

    link.write = fake_write
    return link


def test_parse():
    link = server.Link()
    link.connected = True

    link.on_line("ENV,1,24.5,58.0,OK")
    s = link.snapshot()
    assert s["temp"] == 24.5 and s["hum"] == 58.0, s
    assert s["sensor_status"] == "ok" and s["stale"] is False, s
    assert s["seq"] == 1

    last_ts = link.last_valid_ts
    time.sleep(0.05)
    link.on_line("ERR,DHT11,3")
    s = link.snapshot()
    assert s["sensor_status"] == "err", s
    assert s["last_error"] == "3", s
    assert link.last_valid_ts == last_ts, "ERR 不应刷新最后有效时间"
    assert s["temp"] == 24.5, "ERR 应保留上次有效读数"

    # 过期判定
    link.last_valid_ts = time.time() - 8.0
    assert link.snapshot()["stale"] is True

    # 非法数值不应进入缓存
    link.on_line("ENV,9,nan,50.0,OK")
    link.on_line("ENV,10,99.0,50.0,OK")   # 温度超范围
    assert link.snapshot()["seq"] == 1, "非法样本不应覆盖缓存"

    # 历史上限
    for i in range(200):
        link.on_line("ENV,%d,20.0,50.0,OK" % i)
    assert len(link.history) == server.HISTORY_MAX == 180, len(link.history)
    print("[PASS] 解析/缓存/过期/历史上限")


def test_sync(offset):
    dev = FakeDevice(pos=offset)
    link = make_link(dev)
    t0 = time.time()
    res = link.do_sync()
    dt = time.time() - t0
    assert res["state"] == "ok", "offset=%d -> %s" % (offset, res)
    assert dt < server.SYNC_TIMEOUT + 0.5, "事务超时: %.2fs" % dt
    return res


def test_sync_all():
    for k in range(7):
        res = test_sync(k)
        print("[PASS] 偏移 %d 恢复成功  probe_N=%s pad=%s  %s"
              % (k, res.get("probe_n"), res.get("pad"), res.get("msg")))


def test_reject():
    """非法完整包: 7 个 0xFF 单独发送时应返回 INVALID (探测包本身)"""
    dev = FakeDevice(pos=0)
    link = make_link(dev)
    results = []
    original = link.on_line

    def spy(line):
        if line.startswith("TIME,"):
            results.append(line)
        original(line)

    link.on_line = spy
    link.write(bytes([0xFF]) * 7)
    time.sleep(0.2)
    assert results and results[0] == "TIME,INVALID", results
    print("[PASS] 非法完整包返回 TIME,INVALID")


if __name__ == "__main__":
    print("=== 上位机离线自检 ===")
    test_parse()
    test_reject()
    test_sync_all()
    print("=== 全部通过 ===")
